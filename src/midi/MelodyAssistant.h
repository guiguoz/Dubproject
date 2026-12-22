#pragma once

#include "engine/Transport.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace midi {

// ─────────────────────────────────────────────────────────────────────────────
// MelodyAssistant
//
// S'intercale entre l'instrument (clavier MIDI ou EWI) et Serum. À partir d'UNE
// note jouée et de la tonalité du projet :
//   Off   → la note passe telle quelle.
//   Chord → note + tierce + quinte, prises dans la gamme.
//   Motif → phrase construite sur la note, calée sur les doubles-croches du
//           transport (horloge libre au BPM si arrêté). Deux densités : Motif
//           (rythmé, 1 mesure) et SparseMotif (aéré, 2 mesures).
//           En lecture, la phrase suit la mesure : après la première note, elle
//           reprend là où en est la mesure, quel que soit le moment de l'appui.
//   Continue → ce qui est joué passe tel quel et est retenu (4 dernières mesures).
//           Après un silence adapté au débit du jeu, la phrase est prolongée à la
//           mesure sur 4 mesures (8 si elle en dure plus de 2) : même rythme,
//           mélodie déplacée dans la gamme, fin sur la tonique. Rejouer reprend
//           la main immédiatement.
//
// Dès que l'assistant est actif, une note hors gamme est ramenée à la note de gamme juste en
// dessous. Sans tonalité (root < 0), l'assistant se comporte comme Off.
//
// C++ pur (pas de JUCE) pour être testable. Threads : setConfig / requestReset
// depuis n'importe quel thread, tout le reste sur l'audio thread. Aucune
// allocation, aucun lock.
//
// Ordre d'appel par bloc : beginBlock → noteOn / noteOff → render.
// `sink(int offset, bool on, int channel, int note, int velocity)` reçoit les
// notes à envoyer au synthé.
// ─────────────────────────────────────────────────────────────────────────────
class MelodyAssistant
{
public:
    enum class Mode  { Off = 0, Chord = 1, Motif = 2, SparseMotif = 3, Continue = 4 };
    enum class Scale { Major = 0, Minor = 1, Dorian = 2 };

    // root : 0=C … 11=B, -1 = aucune tonalité.
    void setConfig(Mode mode, int root, Scale scale) noexcept
    {
        const bool hasKey = root >= 0 && root < 12;
        const int packed = (hasKey ? static_cast<int>(mode) : 0)
                         | ((hasKey ? root : 0) << 4)
                         | (static_cast<int>(scale) << 8);
        config_.store(packed, std::memory_order_relaxed);
    }

    // Vrai pendant que l'assistant joue la suite (mode Continue). Tout thread.
    bool isContinuing() const noexcept { return continuing_.load(std::memory_order_relaxed); }

    // Coupe toutes les notes au prochain bloc (panic).
    void requestReset() noexcept { resetPending_.store(true, std::memory_order_release); }

    // ── Théorie (fonctions pures) ────────────────────────────────────────────

    // Ramène une note dans la gamme (vers le bas, d'un demi-ton au plus).
    static int snapToScale(int note, int root, Scale scale) noexcept
    {
        // Une gamme à 7 notes n'a jamais deux notes consécutives manquantes.
        return degreeOf(note, root, scale) >= 0 ? note : note - 1;
    }

    // Note située `steps` degrés au-dessus d'une note DÉJÀ dans la gamme.
    static int stepInScale(int note, int steps, int root, Scale scale) noexcept
    {
        const auto& iv = intervals(scale);
        const int degree = degreeOf(note, root, scale);
        const int target = degree + steps;
        return note - iv[static_cast<std::size_t>(degree)]
                    + iv[static_cast<std::size_t>(target % 7)] + 12 * (target / 7);
    }

    // Quinte de l'accord. Sur le degré dont la quinte est diminuée (dissonante),
    // on prend la sixte : l'accord devient un renversement majeur, consonant.
    static int fifthOf(int note, int root, Scale scale) noexcept
    {
        const int fifth = stepInScale(note, 4, root, scale);
        return fifth - note == 6 ? stepInScale(note, 5, root, scale) : fifth;
    }

    // ── Audio thread ─────────────────────────────────────────────────────────

    // Applique un éventuel changement de mode/tonalité ou un reset.
    template <typename Sink>
    void beginBlock(Sink&& sink) noexcept
    {
        const int  packed = config_.load(std::memory_order_relaxed);
        const auto mode   = static_cast<Mode>(packed & 0xF);
        root_  = (packed >> 4) & 0xF;
        scale_ = static_cast<Scale>(packed >> 8);

        const bool reset = resetPending_.exchange(false, std::memory_order_acquire);
        if (reset || mode != mode_)
            releaseAll(sink);
        mode_ = mode;
    }

    template <typename Sink>
    void noteOn(int channel, int note, int velocity, Sink&& sink) noexcept
    {
        removeHeld(channel, note, sink);          // double note-on sans note-off
        if (numHeld_ == kMaxHeld)
            removeHeld(held_[0].channel, held_[0].note, sink);

        Held h;
        h.channel  = channel;
        h.note     = note;
        h.velocity = velocity;

        if (isMotif(mode_))
        {
            startPending_ = true;                 // joué par render()
        }
        else if (mode_ == Mode::Continue)
        {
            const int base = snapToScale(note, root_, scale_);
            stopMotifNote(0, sink);
            // La suite est bien lancée : nouvelle phrase. Elle démarre à peine :
            // la personne n'avait pas fini la sienne, on garde le début.
            if (contBar_ >= 0 && nextStep_ > contBar_ * kStepsPerBar + kStepsPerBeat) phraseSize_ = 0;
            contBar_ = -1;
            addVoice(h, base, velocity, sink);
            capture(note, scaleIndex(base), velocity, channel);
        }
        else if (mode_ == Mode::Chord)
        {
            const int base = snapToScale(note, root_, scale_);
            addVoice(h, base, velocity, sink);
            addVoice(h, stepInScale(base, 2, root_, scale_), soften(velocity), sink);
            addVoice(h, fifthOf(base, root_, scale_),        soften(velocity), sink);
        }
        else
        {
            addVoice(h, note, velocity, sink);
        }
        held_[static_cast<std::size_t>(numHeld_++)] = h;
    }

    template <typename Sink>
    void noteOff(int channel, int note, Sink&& sink) noexcept
    {
        removeHeld(channel, note, sink);
        // Il reste une note tenue : la phrase continue dessus, sans repartir.
        if (numHeld_ == 0)
            stopMotifNote(0, sink);
    }

    template <typename Sink>
    void releaseAll(Sink&& sink) noexcept
    {
        while (numHeld_ > 0)
            removeHeld(held_[0].channel, held_[0].note, sink);
        stopMotifNote(0, sink);
        startPending_ = false;
        clearPhrase();
    }

    // Joue la phrase sur [ts.samplePos, ts.samplePos + numSamples).
    // `ts` : snapshot pris AVANT Transport::advance() pour ce bloc.
    template <typename Sink>
    void render(engine::TransportState ts, float swing, int numSamples, Sink&& sink) noexcept
    {
        const bool playing = ts.playing;
        if (mode_ == Mode::Continue && ts.samplesPerStep > 1.0)
        {
            renderContinue(ts, swing, numSamples, sink);
            return;
        }
        if (!isMotif(mode_) || numHeld_ == 0 || ts.samplesPerStep <= 1.0)
        {
            wasPlaying_ = playing;
            return;
        }

        // Play ou stop pendant qu'une note est tenue : la phrase repart.
        if (playing != wasPlaying_)
            startPending_ = true;
        wasPlaying_ = playing;

        if (!playing)
        {
            if (startPending_) freePos_ = 0;
            ts.samplePos = freePos_;
            freePos_ += numSamples;
        }

        const int64_t start = ts.samplePos;
        const int64_t end   = start + numSamples;
        const int64_t cur   = engine::stepIndexAt(ts, start);

        if (startPending_)
        {
            // Première note tout de suite (aucune latence ressentie). Jouée juste
            // avant un pas, elle compte pour ce pas : pas de doublon.
            startPending_ = false;
            const double toNext = static_cast<double>(engine::sampleOfStep(ts, cur + 1) - start);
            nextStep_ = toNext < ts.samplesPerStep * 0.5 ? cur + 2 : cur + 1;
            playPhraseStep(0, 0, ts.samplesPerStep, sink);
        }
        else if (nextStep_ < cur - 1 || nextStep_ > cur + 2)
        {
            // La grille a bougé (BPM changé, retour à 0) : prochain pas.
            nextStep_ = cur + 1;
        }

        for (;;)
        {
            const int64_t at = swungSampleOfStep(ts, nextStep_, swing);
            if (at >= end) break;

            const int offset = static_cast<int>(std::max<int64_t>(0, at - start));
            playPhraseStep(static_cast<int>(nextStep_ % kPhraseSteps),
                           offset, ts.samplesPerStep, sink);
            ++nextStep_;
        }

        advanceGate(numSamples, sink);
    }

private:
    static constexpr int kMaxHeld     = 16;
    static constexpr int kPhraseSteps = 32;

    enum class Tone : uint8_t { Rest, Root, Second, Third, Fifth, Octave };
    struct PhraseStep { Tone tone; uint8_t length; };   // durée en doubles-croches

    static constexpr int kStepsPerBar    = 16;
    static constexpr int kMaxPhraseBars  = 4;
    static constexpr int kMaxPhrase      = kMaxPhraseBars * kStepsPerBar;   // une note par pas
    static constexpr int kDefaultGap     = 8;                  // débit supposé après une seule note
    static constexpr int kStepsPerBeat   = 4;

    // Note retenue en mode Continue. `index` : rang dans la gamme (7 par octave).
    struct PhraseNote
    {
        int     index = 0, velocity = 0, channel = 1;
        int     heldNote = -1;                    // touche encore enfoncée, -1 = relâchée
        int64_t step     = -1;                    // -1 = pas encore datée (fait par render)
        int     length   = 1;
    };

    static bool isMotif(Mode m) noexcept { return m == Mode::Motif || m == Mode::SparseMotif; }

    static PhraseStep phraseStep(Mode mode, int index) noexcept
    {
        static constexpr PhraseStep r { Tone::Rest, 0 };
        // Rythmé : une mesure, répétée.
        static constexpr std::array<PhraseStep, 16> busy {{
            { Tone::Root, 2 },   r, r, { Tone::Fifth, 1 },
            r, r, { Tone::Third, 2 },  r,
            { Tone::Root, 1 },   r, { Tone::Fifth, 2 }, r,
            { Tone::Octave, 1 }, r, { Tone::Second, 2 }, r
        }};
        // Aéré (dub) : deux mesures, à contretemps, avec de vrais silences.
        static constexpr std::array<PhraseStep, kPhraseSteps> sparse {{
            { Tone::Root, 3 },   r, r, r,
            r, r, { Tone::Third, 1 },  r,
            r, r, { Tone::Fifth, 4 },  r,
            r, r, r, r,
            r, r, r, { Tone::Root, 2 },
            r, r, { Tone::Octave, 5 }, r,
            r, r, r, r,
            r, r, r, r
        }};
        const auto i = static_cast<std::size_t>(index);
        return mode == Mode::SparseMotif ? sparse[i] : busy[i % busy.size()];
    }

    static const std::array<int, 7>& intervals(Scale s) noexcept
    {
        static constexpr std::array<int, 7> major  { 0, 2, 4, 5, 7, 9, 11 };
        static constexpr std::array<int, 7> minor  { 0, 2, 3, 5, 7, 8, 10 };
        static constexpr std::array<int, 7> dorian { 0, 2, 3, 5, 7, 9, 10 };
        return s == Scale::Major ? major : s == Scale::Minor ? minor : dorian;
    }

    // Degré 0-6 de la note dans la gamme, -1 si hors gamme.
    static int degreeOf(int note, int root, Scale scale) noexcept
    {
        const int pc = (note - root + 24) % 12;
        const auto& iv = intervals(scale);
        for (int d = 0; d < 7; ++d)
            if (iv[static_cast<std::size_t>(d)] == pc) return d;
        return -1;
    }

    // Rang d'une note DÉJÀ dans la gamme, et l'inverse. 0, 7, 14… = tonique.
    int scaleIndex(int note) const noexcept
    {
        return (note - root_ + 12) / 12 * 7 + degreeOf(note, root_, scale_);
    }
    int noteOfIndex(int index) const noexcept
    {
        return root_ - 12 + index / 7 * 12 + intervals(scale_)[static_cast<std::size_t>(index % 7)];
    }

    // Position d'un pas, swing compris. Borné sous 1 pas : un pas swingué reste
    // avant le pas suivant.
    static int64_t swungSampleOfStep(const engine::TransportState& ts, int64_t step, float swing) noexcept
    {
        const double sw = (step & 1) != 0 ? std::clamp(static_cast<double>(swing), 0.0, 0.95) : 0.0;
        return engine::sampleOfStep(ts, step) + static_cast<int64_t>(std::round(sw * ts.samplesPerStep));
    }

    static int soften(int velocity) noexcept { return std::max(1, velocity * 4 / 5); }

    struct Held
    {
        int channel = 1, note = 0, velocity = 0;
        int numVoices = 0;
        std::array<int, 3> voices {};             // notes réellement envoyées
    };

    // Deux notes tenues peuvent partager une voix (La et Do ont Do et Mi en
    // commun) : le note-off ne part qu'au dernier relâchement.
    uint8_t& voiceCount(int channel, int note) noexcept
    {
        return voiceCount_[static_cast<std::size_t>(((channel - 1) & 0xF) * 128 + note)];
    }

    template <typename Sink>
    void startVoice(int offset, int channel, int note, int velocity, Sink&& sink) noexcept
    {
        auto& count = voiceCount(channel, note);
        if (count > 0) sink(offset, false, channel, note, 0);
        ++count;
        sink(offset, true, channel, note, velocity);
    }

    template <typename Sink>
    void stopVoice(int offset, int channel, int note, Sink&& sink) noexcept
    {
        auto& count = voiceCount(channel, note);
        if (count > 0 && --count == 0) sink(offset, false, channel, note, 0);
    }

    template <typename Sink>
    void addVoice(Held& h, int note, int velocity, Sink&& sink) noexcept
    {
        if (note < 0 || note > 127) return;
        h.voices[static_cast<std::size_t>(h.numVoices++)] = note;
        startVoice(0, h.channel, note, velocity, sink);
    }

    template <typename Sink>
    void removeHeld(int channel, int note, Sink&& sink) noexcept
    {
        for (int i = 0; i < numHeld_; ++i)
        {
            const Held h = held_[static_cast<std::size_t>(i)];
            if (h.channel != channel || h.note != note) continue;
            for (int v = 0; v < h.numVoices; ++v)
                stopVoice(0, h.channel, h.voices[static_cast<std::size_t>(v)], sink);
            for (int j = i + 1; j < numHeld_; ++j)
                held_[static_cast<std::size_t>(j - 1)] = held_[static_cast<std::size_t>(j)];
            --numHeld_;
            return;
        }
    }

    template <typename Sink>
    void stopMotifNote(int offset, Sink&& sink) noexcept
    {
        if (motifNote_ < 0) return;
        stopVoice(offset, motifChannel_, motifNote_, sink);
        motifNote_ = -1;
    }

    template <typename Sink>
    void playPhraseStep(int index, int offset, double samplesPerStep, Sink&& sink) noexcept
    {
        const PhraseStep step = phraseStep(mode_, index);
        if (step.tone == Tone::Rest) return;

        const Held& h = held_[static_cast<std::size_t>(numHeld_ - 1)];   // dernière jouée
        const int base = snapToScale(h.note, root_, scale_);
        int note = base;
        switch (step.tone)
        {
            case Tone::Second: note = stepInScale(base, 1, root_, scale_); break;
            case Tone::Third:  note = stepInScale(base, 2, root_, scale_); break;
            case Tone::Fifth:  note = fifthOf(base, root_, scale_);        break;
            case Tone::Octave: note = base + 12;                           break;
            case Tone::Root:
            case Tone::Rest:   break;
        }

        startMotifNote(offset, h.channel, note, index == 0 ? h.velocity : soften(h.velocity),
                       step.length, samplesPerStep, sink);
    }

    template <typename Sink>
    void startMotifNote(int offset, int channel, int note, int velocity, int lengthSteps,
                        double samplesPerStep, Sink&& sink) noexcept
    {
        stopMotifNote(std::min(offset, motifGate_), sink);
        if (note < 0 || note > 127) return;
        startVoice(offset, channel, note, velocity, sink);
        motifNote_    = note;
        motifChannel_ = channel;
        motifGate_    = offset + static_cast<int>(lengthSteps * samplesPerStep * 0.9);
    }

    template <typename Sink>
    void advanceGate(int numSamples, Sink&& sink) noexcept
    {
        if (motifNote_ < 0) return;
        if (motifGate_ < numSamples) stopMotifNote(motifGate_, sink);
        else                         motifGate_ -= numSamples;
    }

    // ── Mode Continue ────────────────────────────────────────────────────────

    PhraseNote& phraseAt(int i) noexcept { return phrase_[static_cast<std::size_t>(i)]; }

    void clearPhrase() noexcept
    {
        phraseSize_ = 0;
        contBar_    = -1;
        continuing_.store(false, std::memory_order_relaxed);
    }

    void erasePhraseNote(int i) noexcept
    {
        for (int j = i + 1; j < phraseSize_; ++j) phraseAt(j - 1) = phraseAt(j);
        --phraseSize_;
    }

    void capture(int heldNote, int index, int velocity, int channel) noexcept
    {
        if (phraseSize_ == kMaxPhrase) erasePhraseNote(0);
        PhraseNote p;
        p.index    = index;
        p.velocity = velocity;
        p.channel  = channel;
        p.heldNote = heldNote;
        phraseAt(phraseSize_++) = p;
    }

    bool isHeld(int channel, int note) const noexcept
    {
        for (int i = 0; i < numHeld_; ++i)
        {
            const auto& h = held_[static_cast<std::size_t>(i)];
            if (h.channel == channel && h.note == note) return true;
        }
        return false;
    }

    // Plus grand écart entre deux notes de la phrase, en pas (une mesure au plus).
    int64_t largestGap() noexcept
    {
        if (phraseSize_ < 2) return kDefaultGap;
        int64_t gap = 0;
        for (int i = 1; i < phraseSize_; ++i)
            gap = std::max(gap, phraseAt(i).step - phraseAt(i - 1).step);
        return std::min<int64_t>(gap, kStepsPerBar);
    }

    // Longueur de la phrase : 1, 2 ou 4 mesures (3 → 4, pour rester carré).
    int phraseBars() noexcept
    {
        const auto bars = static_cast<int>(phraseAt(phraseSize_ - 1).step / kStepsPerBar
                                           - phraseAt(0).step / kStepsPerBar) + 1;
        return bars == 3 ? 4 : bars;
    }

    int phrasePasses() noexcept { return std::max(2, 4 / phraseBars()); }

    // Date les notes jouées et relâchées pendant ce bloc (`step` = pas le plus proche).
    void stampPhrase(int64_t step) noexcept
    {
        for (int i = 0; i < phraseSize_; ++i)
        {
            auto& p = phraseAt(i);
            if (p.step < 0)
            {
                p.step = step;
                // Une seule note par pas : la dernière jouée l'emporte.
                if (i > 0 && phraseAt(i - 1).step == step) erasePhraseNote(--i);
            }
            auto& q = phraseAt(i);
            if (q.heldNote >= 0 && !isHeld(q.channel, q.heldNote))
            {
                q.length   = static_cast<int>(std::clamp<int64_t>(step - q.step, 1, kStepsPerBar));
                q.heldNote = -1;
            }
        }
        // Seules les dernières mesures jouées comptent.
        while (phraseSize_ > 0
               && phraseAt(0).step / kStepsPerBar < phraseAt(phraseSize_ - 1).step / kStepsPerBar - (kMaxPhraseBars - 1))
            erasePhraseNote(0);
    }

    template <typename Sink>
    void renderContinue(engine::TransportState ts, float swing, int numSamples, Sink&& sink) noexcept
    {
        if (!ts.playing)
        {
            if (phraseSize_ == 0 || phraseAt(0).step < 0) freePos_ = 0;   // 1re note = 1er temps
            ts.samplePos = freePos_;
            freePos_ += numSamples;
        }
        const int64_t start = ts.samplePos;
        const int64_t end   = start + numSamples;
        const int64_t cur   = engine::stepIndexAt(ts, start);

        // Play, stop ou BPM changé : les positions retenues ne veulent plus rien dire.
        const bool dated = phraseSize_ > 0 && phraseAt(0).step >= 0;
        if (dated && (ts.playing != wasPlaying_ || std::abs(cur - lastStep_) > 1))
        {
            stopMotifNote(0, sink);
            clearPhrase();
        }
        wasPlaying_ = ts.playing;
        lastStep_   = engine::stepIndexAt(ts, end);

        const bool    nextIsNearer = static_cast<double>(engine::sampleOfStep(ts, cur + 1) - start)
                                   < ts.samplesPerStep * 0.5;
        const int64_t nearest = nextIsNearer ? cur + 1 : cur;
        stampPhrase(nearest);

        if (phraseSize_ > 0 && numHeld_ == 0 && contBar_ < 0)
        {
            // La suite part toujours d'un premier temps, et seulement si la note
            // suivante est clairement en retard sur le débit de la phrase : sinon
            // elle couperait la parole à quelqu'un qui joue lentement.
            const int64_t lastOnset = phraseAt(phraseSize_ - 1).step;
            const int64_t gap       = largestGap();
            const int64_t earliest  = lastOnset + gap + std::max<int64_t>(kStepsPerBeat, gap / 2);
            // `nearest - 1` : une note qui déborde d'un pas sur la mesure est tolérée.
            contBar_  = std::max((std::max(earliest, nearest - 1) + kStepsPerBar - 1) / kStepsPerBar,
                                 lastOnset / kStepsPerBar + 1);
            nextStep_ = contBar_ * kStepsPerBar;
        }

        while (contBar_ >= 0)
        {
            const int64_t at = swungSampleOfStep(ts, nextStep_, swing);
            if (at >= end) break;

            const auto rel = static_cast<int>(nextStep_ - contBar_ * kStepsPerBar);
            if (rel >= phrasePasses() * phraseBars() * kStepsPerBar)
            {
                clearPhrase();
                break;
            }
            playContinuationStep(rel, static_cast<int>(std::max<int64_t>(0, at - start)),
                                 ts.samplesPerStep, sink);
            ++nextStep_;
        }

        continuing_.store(contBar_ >= 0 && nextStep_ > contBar_ * kStepsPerBar, std::memory_order_relaxed);
        advanceGate(numSamples, sink);
    }

    template <typename Sink>
    void playContinuationStep(int rel, int offset, double samplesPerStep, Sink&& sink) noexcept
    {
        const int64_t firstBar = phraseAt(0).step / kStepsPerBar;
        const int     length   = phraseBars() * kStepsPerBar;
        const int     pass     = rel / length;
        const int     passes   = phrasePasses();
        const int64_t within   = firstBar * kStepsPerBar + rel % length;

        for (int i = 0; i < phraseSize_; ++i)
        {
            const auto& p = phraseAt(i);
            if (p.step != within) continue;

            const bool isEnd = pass == passes - 1 && i == phraseSize_ - 1;
            // Développement de la phrase : à la tierce, en miroir, un degré plus
            // haut, puis telle quelle jusqu'à la tonique.
            int index = p.index;
            if (isEnd)                 index = (p.index + 3) / 7 * 7;
            else if (pass == 0)        index = p.index + 2;
            else if (pass < passes - 1)
                index = pass == 1 ? 2 * phraseAt(0).index - p.index : p.index + 1;

            // Reste dans un registre jouable (Do1 à Do6 environ), à l'octave.
            while (index >= 7 && noteOfIndex(index) > 96) index -= 7;
            while (index < 0 || noteOfIndex(index) < 24)  index += 7;

            startMotifNote(offset, p.channel, noteOfIndex(index), soften(p.velocity),
                           isEnd ? kStepsPerBar / 2 : p.length, samplesPerStep, sink);
            return;
        }
    }

    std::atomic<int>  config_       { 0 };
    std::atomic<bool> resetPending_ { false };
    std::atomic<bool> continuing_   { false };

    // Audio thread uniquement
    Mode  mode_  { Mode::Off };
    int   root_  { 0 };
    Scale scale_ { Scale::Major };

    std::array<Held, kMaxHeld>    held_ {};       // de la plus ancienne à la plus récente
    int                           numHeld_ { 0 };
    std::array<uint8_t, 16 * 128> voiceCount_ {};

    bool    startPending_ { false };
    bool    wasPlaying_   { false };

    std::array<PhraseNote, kMaxPhrase> phrase_ {};   // mode Continue, dans l'ordre joué
    int     phraseSize_   { 0 };
    int64_t contBar_      { -1 };                 // première mesure de la suite, -1 = aucune
    int64_t lastStep_     { 0 };                  // pas attendu au bloc suivant

    int64_t freePos_      { 0 };                  // horloge quand le transport est arrêté
    int64_t nextStep_     { 0 };
    int     motifNote_    { -1 };
    int     motifChannel_ { 1 };
    int     motifGate_    { 0 };                  // samples restants, depuis le début du bloc
};

} // namespace midi
