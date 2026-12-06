#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <vector>
#include <cmath>
#include "engine/SlotPlayer.h"

using namespace engine;

// ─── Helpers ─────────────────────────────────────────────────────────────────

// Cree un PCM mono rempli d'une rampe : data[i] = (i+1) * 0.01f
// Valeur initiale : 0.01f > kFadeThreshold (0.001f) -> declenche le micro-fade.
static SlotPcm makeMono(int numFrames, float value = 0.5f) {
    SlotPcm pcm;
    pcm.numChannels = 1;
    pcm.numFrames   = numFrames;
    pcm.sampleRate  = 44100.f;
    pcm.data.resize(static_cast<size_t>(numFrames), value);
    return pcm;
}

// Cree un PCM mono dont chaque frame a une valeur unique (index + 1) * 0.001f.
// Valeur initiale 0.001f == kFadeThreshold -> PAS de micro-fade (seuil strict >).
static SlotPcm makeMonoRamp(int numFrames) {
    SlotPcm pcm;
    pcm.numChannels = 1;
    pcm.numFrames   = numFrames;
    pcm.sampleRate  = 44100.f;
    pcm.data.resize(static_cast<size_t>(numFrames));
    for (int i = 0; i < numFrames; ++i)
        pcm.data[static_cast<size_t>(i)] = static_cast<float>(i + 1) * 0.001f;
    return pcm;
}

// Cree un PCM stereo interleaved : L[i] = (i+1)*0.001f, R[i] = -(i+1)*0.001f
// Valeur L[0] = 0.001f -> PAS de micro-fade.
static SlotPcm makeStereoRamp(int numFrames) {
    SlotPcm pcm;
    pcm.numChannels = 2;
    pcm.numFrames   = numFrames;
    pcm.sampleRate  = 44100.f;
    pcm.data.resize(static_cast<size_t>(numFrames) * 2u);
    for (int i = 0; i < numFrames; ++i) {
        pcm.data[static_cast<size_t>(i) * 2u]      =  static_cast<float>(i + 1) * 0.001f;
        pcm.data[static_cast<size_t>(i) * 2u + 1u] = -static_cast<float>(i + 1) * 0.001f;
    }
    return pcm;
}

// TransportState minimal (non utilise par le rendu en M3 mais requis par l'API).
static TransportState makeTS() {
    TransportState ts;
    ts.samplePos      = 0;
    ts.sampleRate     = 44100.0;
    ts.bpm            = 120.0;
    ts.samplesPerBeat = 22050.0;
    ts.samplesPerStep = 5512.5;
    ts.playing        = true;
    return ts;
}

// Construit un EngineEvent Trigger pour un slot donne.
static EngineEvent makeTrigger(int slot) {
    EngineEvent ev{};
    ev.time = 0;
    ev.type = EventType::Trigger;
    ev.slot = static_cast<uint8_t>(slot);
    return ev;
}

// Wrap un EngineEvent en EventWithOffset (offset 0 par defaut).
static EventWithOffset wrap(const EngineEvent& ev, int32_t offset = 0) {
    return { offset, ev };
}

// Wrap un tableau d'EngineEvent en EventWithOffset.
static void wrapAll(const EngineEvent* src, int count,
                    EventWithOffset* dst) {
    for (int i = 0; i < count; ++i)
        dst[i] = { 0, src[i] };
}

// ─── T-SP1a : ONE-SHOT mono -> sortie bit-identique au PCM (gain 1.0) ─────────
TEST_CASE("T-SP1a: ONE-SHOT mono output is bit-identical to PCM (no fade)", "[slotplayer]") {
    // Valeur frame 0 = 0.001f (== threshold, pas de fade)
    const int N = 32;
    SlotPlayer sp;
    sp.loadSlot(0, makeMonoRamp(N), PlayMode::OneShot);

    const auto ts = makeTS();
    const EngineEvent ev = makeTrigger(0);

    std::vector<float> out(static_cast<size_t>(N) * 2u, 0.f);
    sp.processBlock(ts, out.data(), N, &wrap(ev), 1);

    // Verifier chaque frame : L == R == pcm[i]
    for (int i = 0; i < N; ++i) {
        const float expected = static_cast<float>(i + 1) * 0.001f;
        REQUIRE(out[static_cast<size_t>(i) * 2u]      == expected);
        REQUIRE(out[static_cast<size_t>(i) * 2u + 1u] == expected);
    }
}

// ─── T-SP1b : ONE-SHOT stereo -> sortie bit-identique ─────────────────────────
TEST_CASE("T-SP1b: ONE-SHOT stereo output is bit-identical to PCM", "[slotplayer]") {
    const int N = 16;
    SlotPlayer sp;
    sp.loadSlot(0, makeStereoRamp(N), PlayMode::OneShot);

    const auto ts = makeTS();
    const EngineEvent ev = makeTrigger(0);

    std::vector<float> out(static_cast<size_t>(N) * 2u, 0.f);
    sp.processBlock(ts, out.data(), N, &wrap(ev), 1);

    for (int i = 0; i < N; ++i) {
        const float expL =  static_cast<float>(i + 1) * 0.001f;
        const float expR = -static_cast<float>(i + 1) * 0.001f;
        REQUIRE(out[static_cast<size_t>(i) * 2u]      == expL);
        REQUIRE(out[static_cast<size_t>(i) * 2u + 1u] == expR);
    }
}

// ─── T-SP1c : FREE -> meme chemin de rendu que ONE-SHOT ───────────────────────
TEST_CASE("T-SP1c: FREE mode output matches PCM for first N frames", "[slotplayer]") {
    const int N = 24;
    SlotPlayer sp;
    sp.loadSlot(0, makeMonoRamp(N), PlayMode::Free);

    const auto ts = makeTS();
    const EngineEvent ev = makeTrigger(0);

    std::vector<float> out(static_cast<size_t>(N) * 2u, 0.f);
    sp.processBlock(ts, out.data(), N, &wrap(ev), 1);

    for (int i = 0; i < N; ++i) {
        const float expected = static_cast<float>(i + 1) * 0.001f;
        REQUIRE(out[static_cast<size_t>(i) * 2u]      == expected);
        REQUIRE(out[static_cast<size_t>(i) * 2u + 1u] == expected);
    }
}

// ─── T-SP1d : slot mute -> sortie = zero ─────────────────────────────────────
TEST_CASE("T-SP1d: muted slot produces zero output", "[slotplayer]") {
    const int N = 16;
    SlotPlayer sp;
    sp.loadSlot(0, makeMonoRamp(N), PlayMode::OneShot);

    // Muter via un evenement Mute avant le Trigger
    const auto ts = makeTS();
    EngineEvent evs[2];
    evs[0].time = 0; evs[0].type = EventType::Mute;    evs[0].slot = 0;
    evs[1].time = 0; evs[1].type = EventType::Trigger;  evs[1].slot = 0;

    std::vector<float> out(static_cast<size_t>(N) * 2u, 0.f);
    EventWithOffset wrappedEvs[2];
    wrapAll(evs, 2, wrappedEvs);
    sp.processBlock(ts, out.data(), N, wrappedEvs, 2);

    for (int i = 0; i < N * 2; ++i)
        REQUIRE(out[static_cast<size_t>(i)] == 0.f);
}

// ─── T-SP1e : retrigger -> fade-out ancienne voix, nouvelle demarre a plein gain ─
// L'ancienne voix fond sur kRetrigFadeLen=64 frames (≈1.5 ms) ; la nouvelle
// demarre immediatement a gain plein -> attaque preservee, pas de doublement durable.
// Pendant le fade-out (64 frames) : sortie ∈ [C, 2·C] (bref overlap).
// Apres le fade-out : seule la nouvelle voix -> sortie exactement C.
TEST_CASE("T-SP1e: retrigger - fade-out ancienne voix, nouvelle voix a plein gain", "[slotplayer]") {
    const int   N = 1000;
    const float C = 0.001f;   // == kFadeThreshold -> pas de micro-fade au 1er trigger
    SlotPlayer sp;
    sp.loadSlot(0, makeMono(N, C), PlayMode::OneShot);

    const auto ts = makeTS();

    // Premier trigger : voice[0] demarre sans micro-fade (C == threshold, strict >).
    // On rend 500 frames -> voice[0].readPos=500, encore active.
    {
        const EngineEvent ev = makeTrigger(0);
        std::vector<float> dummy(static_cast<size_t>(500) * 2u, 0.f);
        sp.processBlock(ts, dummy.data(), 500, &wrap(ev), 1);
        REQUIRE(sp.isVoiceActive(0));
    }

    // Second trigger : voice[0] fade-out sur kRetrigFadeLen=64 frames,
    // voice[1] demarre a plein gain (pas de fade-in force sur retrigger).
    // Pendant le fade : overlap bref [C, 2·C]. Apres : exactement C.
    {
        constexpr int kFade = 64;   // kRetrigFadeLen
        const EngineEvent ev = makeTrigger(0);
        std::vector<float> out(static_cast<size_t>(kFade + 64) * 2u, 0.f);
        sp.processBlock(ts, out.data(), kFade + 64, &wrap(ev), 1);

        for (int f = 0; f < kFade; ++f) {
            const float v = out[static_cast<size_t>(f) * 2u];
            REQUIRE(v >= Catch::Approx(C).margin(1e-6f));
            REQUIRE(v <= Catch::Approx(2.f * C).margin(1e-6f));
        }
        for (int f = kFade; f < kFade + 64; ++f)
            REQUIRE(out[static_cast<size_t>(f) * 2u] == Catch::Approx(C).margin(1e-6f));
    }
}

// ─── T-SP1h : multi-retrigger -> une seule voix active apres le fade-out ──────
TEST_CASE("T-SP1h: multi-retrigger - apres fade-out, une seule voix a plein gain", "[slotplayer]") {
    const int   N = 10000;
    const float C = 0.001f;   // == kFadeThreshold -> pas de micro-fade sur trigger initial
    SlotPlayer sp;
    sp.loadSlot(0, makeMono(N, C), PlayMode::Free);

    const auto ts = makeTS();

    // Guard Free mode : seul le premier trigger demarre la voix.
    // Les triggers suivants sont ignores (voix deja active non-fading).
    // Apres kCrossfadeLen=256 frames de fade-in (fade-V) : sortie exactement C.
    constexpr int kFade  = 256;   // kCrossfadeLen - duree du fade-V au demarrage
    constexpr int kBlock = 300;   // > kFade : fade-in termine avant la fin du bloc

    for (int trig = 0; trig < 5; ++trig) {
        const EngineEvent ev = makeTrigger(0);
        std::vector<float> out(static_cast<size_t>(kBlock) * 2u, 0.f);
        sp.processBlock(ts, out.data(), kBlock, &wrap(ev), 1);

        // Apres le fade-in (trig=0) ou sans fade (trig>0, guard bloque) : sortie = C
        for (int f = kFade; f < kBlock; ++f)
            REQUIRE(out[static_cast<size_t>(f) * 2u] == Catch::Approx(C).margin(1e-6f));
    }
}


// ─── T-SP1f : micro-fade -> les 16 premiers frames ont un fade-in ──────────────
TEST_CASE("T-SP1f: micro-fade applies to first 16 frames when first sample > 0.001f", "[slotplayer]") {
    // makeMono(N, 0.5f) : data[i] = 0.5f, premier sample = 0.5f > 0.001f -> fade
    const int N = 32;
    const float pcmValue = 0.5f;
    SlotPlayer sp;
    sp.loadSlot(0, makeMono(N, pcmValue), PlayMode::OneShot);

    const auto ts = makeTS();
    const EngineEvent ev = makeTrigger(0);

    std::vector<float> out(static_cast<size_t>(N) * 2u, 0.f);
    sp.processBlock(ts, out.data(), N, &wrap(ev), 1);

    // Pendant les 16 premiers frames, le gain va de 0 -> 1 (lineaire, step = 1/16).
    // frame 0 : fadeGain=0 -> g=0, puis fadeGain += 1/16
    // frame 1 : fadeGain=1/16 -> g=1/16
    // ...
    // frame 15 : fadeGain=15/16 -> g=15/16
    // frame 16+ : fadeGain=1 -> g=1
    for (int f = 0; f < 16; ++f) {
        const float expectedGain = static_cast<float>(f) / 16.f;
        const float expectedVal  = pcmValue * expectedGain;
        REQUIRE(out[static_cast<size_t>(f) * 2u] == expectedVal);
    }

    // Apres le fade : gain = 1.0, valeur = pcmValue
    for (int f = 16; f < N; ++f) {
        REQUIRE(out[static_cast<size_t>(f) * 2u] == pcmValue);
    }
}

// ─── T-SP1g : fin de ONE-SHOT -> voix inactive apres le dernier frame ──────────
TEST_CASE("T-SP1g: ONE-SHOT voice goes silent after last frame", "[slotplayer]") {
    const int N = 8;
    // makeMono sans fade (valeur 0.001f == threshold, pas de fade)
    SlotPlayer sp;
    sp.loadSlot(0, makeMonoRamp(N), PlayMode::OneShot);

    const auto ts = makeTS();

    // Premier bloc : trigger + N frames -> consomme tout le PCM
    {
        const EngineEvent ev = makeTrigger(0);
        std::vector<float> out(static_cast<size_t>(N) * 2u, 0.f);
        sp.processBlock(ts, out.data(), N, &wrap(ev), 1);
    }

    // Deuxieme bloc : sans evenement -> sortie doit etre zero
    {
        std::vector<float> out(static_cast<size_t>(N) * 2u, 0.f);
        sp.processBlock(ts, out.data(), N, nullptr, 0);

        for (int i = 0; i < N * 2; ++i)
            REQUIRE(out[static_cast<size_t>(i)] == 0.f);
    }
}

// ─── T-SP6 : spatialisation pan + Haas (M9 etape 6) ──────────────────────────
//
// V1 (Sampler) : loi egal-power gL=cos(angle), gR=sin(angle),
// angle = (pan+1)·π/4 ; Haas applique au canal faible (retard width × 25 ms).
// V2 : identite quand pan == 0 && width == 0 (transparence T-SP1).

TEST_CASE("T-SP6a: pan +1 -> tout a droite (egal-power, gL=0, gR=1)", "[slotplayer][spatial]") {
    const int N = 32;
    SlotPlayer sp;
    sp.prepareStretchers(1, 44100.f);
    sp.setSpatial(0, 1.0f, 0.f);
    sp.loadSlot(0, makeMonoRamp(N), PlayMode::OneShot);

    const auto ts = makeTS();
    const EngineEvent ev = makeTrigger(0);

    std::vector<float> out(static_cast<size_t>(N) * 2u, 0.f);
    sp.processBlock(ts, out.data(), N, &wrap(ev), 1);

    for (int i = 0; i < N; ++i) {
        const float expected = static_cast<float>(i + 1) * 0.001f;
        REQUIRE(out[static_cast<size_t>(i) * 2u]     == Catch::Approx(0.f).margin(1e-6f));
        REQUIRE(out[static_cast<size_t>(i) * 2u + 1u] == Catch::Approx(expected).margin(1e-6f));
    }
}

TEST_CASE("T-SP6b: Haas width 0.4 -> droit retarde de 441 samples (25 ms x1)", "[slotplayer][spatial]") {
    const int delay = 441;   // int(0.4 × 0.025 × 44100)
    const int N = delay + 16;
    const float v = 0.001f;  // == seuil -> pas de micro-fade
    const float gCentre = 0.70710678f;

    SlotPlayer sp;
    sp.prepareStretchers(1, 44100.f);
    sp.setSpatial(0, 0.f, 0.4f);
    sp.loadSlot(0, makeMono(N, v), PlayMode::OneShot);

    const auto ts = makeTS();
    const EngineEvent ev = makeTrigger(0);

    std::vector<float> out(static_cast<size_t>(N) * 2u, 0.f);
    sp.processBlock(ts, out.data(), N, &wrap(ev), 1);

    for (int f = 0; f < N; ++f) {
        // Gauche jamais retardee : v × cos(π/4)
        REQUIRE(out[static_cast<size_t>(f) * 2u] == Catch::Approx(v * gCentre).margin(1e-6f));
        if (f < delay)
            REQUIRE(out[static_cast<size_t>(f) * 2u + 1u] == Catch::Approx(0.f).margin(1e-6f));
        else
            REQUIRE(out[static_cast<size_t>(f) * 2u + 1u] == Catch::Approx(v * gCentre).margin(1e-6f));
    }
}

TEST_CASE("T-SP6c: setSpatial(0,0) -> identite bit-exact", "[slotplayer][spatial]") {
    const int N = 24;
    SlotPlayer sp;
    sp.prepareStretchers(1, 44100.f);
    sp.setSpatial(0, 0.f, 0.f);
    sp.loadSlot(0, makeMonoRamp(N), PlayMode::OneShot);

    const auto ts = makeTS();
    const EngineEvent ev = makeTrigger(0);

    std::vector<float> out(static_cast<size_t>(N) * 2u, 0.f);
    sp.processBlock(ts, out.data(), N, &wrap(ev), 1);

    for (int i = 0; i < N; ++i) {
        const float expected = static_cast<float>(i + 1) * 0.001f;
        REQUIRE(out[static_cast<size_t>(i) * 2u]     == expected);
        REQUIRE(out[static_cast<size_t>(i) * 2u + 1u] == expected);
    }
}

// ─── T-SP2 : correction sample rate 44.1 kHz -> 48 kHz ───────────────────────
//
// VERROU DE REGRESSION - bug decouvert lors de la migration V2 :
// renderVoice faisait ++readPos (entier) par frame output, sans tenir compte
// du SR du sample. Consequence : sample 44100 Hz joue sur device 48000 Hz
// = ×48000/44100 ≈ ×1.088 de vitesse -> +1.47 demi-tons perceptibles.
//
// Invariant mathematique (441 × 160/147 = 480 exact) :
//   441 PCM frames @44100 Hz doivent s'epuiser en exactement 480 output frames
//   @48000 Hz - ni plus tot (coupe trop tot = ancienne regression), ni plus tard.
//
TEST_CASE("T-SP2: SR 44.1->48 kHz correction - pitch-correct duration", "[slotplayer][sr]") {
    // PCM constant @44100 Hz, valeur == kFadeThreshold -> micro-fade desactive.
    static constexpr int   kPcmFrames   = 441;   // ≡ 0.01 s @44100 Hz
    static constexpr int   kOut48k      = 480;   // 441 × 48000/44100 = 480 (exact)
    static constexpr float kVal         = 0.001f;

    auto makePcm44 = [](float sr = 44100.f) {
        SlotPcm p;
        p.numChannels = 1;
        p.numFrames   = kPcmFrames;
        p.sampleRate  = sr;
        p.data.assign(static_cast<size_t>(kPcmFrames), kVal);
        return p;
    };

    const TransportState ts = makeTS();

    // ── Section A : device 48 kHz - PCM epuise en exactement 480 frames ──────
    SECTION("device 48 kHz: PCM exhausted after 480 output frames") {
        SlotPlayer sp;
        sp.prepareStretchers(1, 48000.f);
        sp.loadSlot(0, makePcm44(), PlayMode::OneShot);

        std::vector<float> out(static_cast<size_t>(kOut48k) * 2u, 0.f);
        const EngineEvent ev = makeTrigger(0);
        sp.processBlock(ts, out.data(), kOut48k, &wrap(ev), 1);

        // Le PCM doit etre entierement consomme : voix inactive.
        REQUIRE_FALSE(sp.isVoiceActive(0));

        // Les 440 premieres frames doivent etre non nulles
        // (le PCM ne peut pas etre epuise avant la frame 479).
        for (int f = 0; f < 440; ++f)
            REQUIRE(out[static_cast<size_t>(f) * 2u] > 0.f);
    }

    // ── Section B : voix encore active a frame 441 (non coupee trop tot) ─────
    // C'est le verrou direct contre la regression :
    // sans correction SR, renderVoice s'arretait a readPos==441 apres 441 output
    // frames. Avec correction, a frame 441 on n'a consomme que 441×(44100/48000)
    // ≈ 405 PCM frames -> voix toujours active.
    SECTION("device 48 kHz: voice still active at output frame 441 (not cut early)") {
        SlotPlayer sp;
        sp.prepareStretchers(1, 48000.f);
        sp.loadSlot(0, makePcm44(), PlayMode::OneShot);

        std::vector<float> out(static_cast<size_t>(kPcmFrames) * 2u, 0.f);
        const EngineEvent ev = makeTrigger(0);
        sp.processBlock(ts, out.data(), kPcmFrames, &wrap(ev), 1);

        // 441 output frames @48 kHz -> 441 × 0.91875 ≈ 405 PCM frames consommees.
        // La voix NE DOIT PAS etre eteinte ici (ce serait la regression).
        REQUIRE(sp.isVoiceActive(0));
    }

    // ── Section C : reference sans delta SR (device == sample SR) ────────────
    // Garantit que le chemin bypass (needsSR=false) reste bit-identical.
    SECTION("device 44.1 kHz (no SR delta): PCM exhausted after 441 output frames") {
        SlotPlayer sp;
        sp.prepareStretchers(1, 44100.f);
        sp.loadSlot(0, makePcm44(44100.f), PlayMode::OneShot);

        std::vector<float> out(static_cast<size_t>(kPcmFrames + 1) * 2u, 0.f);
        const EngineEvent ev = makeTrigger(0);
        sp.processBlock(ts, out.data(), kPcmFrames + 1, &wrap(ev), 1);

        REQUIRE_FALSE(sp.isVoiceActive(0));
        // Frame 441 (index kPcmFrames) = silence : PCM epuise au bon moment.
        REQUIRE(out[static_cast<size_t>(kPcmFrames) * 2u] == 0.f);
    }
}
