#include <catch2/catch_test_macros.hpp>
#include "midi/MelodyAssistant.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <vector>

using midi::MelodyAssistant;
using Mode  = MelodyAssistant::Mode;
using Scale = MelodyAssistant::Scale;

namespace {

constexpr int kA = 9;   // tonique La

struct Event { int64_t time; bool on; int note; int velocity; };

struct Rig
{
    MelodyAssistant   assistant;
    engine::Transport transport;
    std::vector<Event> events;
    std::map<int, bool> sounding;
    int64_t now = 0;
    float swing = 0.f;

    Rig() { transport.prepare(48000.0, 120.0); }   // 6000 samples par double-croche

    auto sink()
    {
        return [this](int offset, bool on, int, int note, int velocity) {
            events.push_back({ now + offset, on, note, velocity });
            if (on) REQUIRE_FALSE(sounding[note]);
            sounding[note] = on;
        };
    }
    void on(int note, int vel = 100) { assistant.beginBlock(sink()); assistant.noteOn(1, note, vel, sink()); }
    void off(int note)               { assistant.beginBlock(sink()); assistant.noteOff(1, note, sink()); }
    void run(int64_t samples, int block = 256)
    {
        while (samples > 0)
        {
            const int n = static_cast<int>(std::min<int64_t>(block, samples));
            assistant.beginBlock(sink());
            assistant.render(transport.snapshot(), swing, n, sink());
            transport.advance(n);
            now += n;
            samples -= n;
        }
    }
    std::vector<int> soundingNotes() const
    {
        std::vector<int> v;
        for (const auto& [n, s] : sounding) if (s) v.push_back(n);
        return v;
    }
    std::vector<Event> ons() const
    {
        std::vector<Event> v;
        for (const auto& e : events) if (e.on) v.push_back(e);
        return v;
    }
};

} // namespace

TEST_CASE("MelodyAssistant -- Off laisse passer la note", "[assist]")
{
    Rig r;
    r.assistant.setConfig(Mode::Off, kA, Scale::Minor);
    r.on(61, 90);
    REQUIRE(r.soundingNotes() == std::vector<int>{ 61 });
    REQUIRE(r.events[0].velocity == 90);
    r.off(61);
    REQUIRE(r.soundingNotes().empty());
}

TEST_CASE("MelodyAssistant -- sans tonalite, equivaut a Off", "[assist]")
{
    Rig r;
    r.assistant.setConfig(Mode::Chord, -1, Scale::Minor);
    r.on(61);
    REQUIRE(r.soundingNotes() == std::vector<int>{ 61 });
}

TEST_CASE("MelodyAssistant -- accords en La mineur", "[assist]")
{
    Rig r;
    r.assistant.setConfig(Mode::Chord, kA, Scale::Minor);
    r.on(57);                                                       // La
    REQUIRE(r.soundingNotes() == std::vector<int>{ 57, 60, 64 });   // La Do Mi
    r.off(57);
    r.on(60);                                                       // Do
    REQUIRE(r.soundingNotes() == std::vector<int>{ 60, 64, 67 });   // Do Mi Sol
    r.off(60);
    r.on(61);                                                       // Do# -> Do
    REQUIRE(r.soundingNotes() == std::vector<int>{ 60, 64, 67 });
    r.off(61);
    r.on(59);                                                       // Si : pas de quinte diminuee
    REQUIRE(r.soundingNotes() == std::vector<int>{ 59, 62, 67 });   // Si Re Sol
    r.off(59);
    REQUIRE(r.soundingNotes().empty());
}

TEST_CASE("MelodyAssistant -- toutes tonalites : dans la gamme et sans triton", "[assist]")
{
    for (int root = 0; root < 12; ++root)
        for (auto scale : { Scale::Major, Scale::Minor, Scale::Dorian })
            for (int note = 1; note < 110; ++note)
            {
                const int base = MelodyAssistant::snapToScale(note, root, scale);
                REQUIRE((note - base == 0 || note - base == 1));
                const int third = MelodyAssistant::stepInScale(base, 2, root, scale);
                const int fifth = MelodyAssistant::fifthOf(base, root, scale);
                for (int n : { base, third, fifth })
                    REQUIRE(MelodyAssistant::snapToScale(n, root, scale) == n);
                REQUIRE((third - base == 3 || third - base == 4));
                REQUIRE((fifth - base == 7 || fifth - base == 8));
                REQUIRE(MelodyAssistant::stepInScale(base, 7, root, scale) == base + 12);
            }
}

TEST_CASE("MelodyAssistant -- voix partagees entre deux accords", "[assist]")
{
    Rig r;
    r.assistant.setConfig(Mode::Chord, kA, Scale::Minor);
    r.on(57);
    r.on(60);
    r.off(57);   // Do et Mi restent tenus par le second accord
    REQUIRE(r.soundingNotes() == std::vector<int>{ 60, 64, 67 });
    r.off(60);
    REQUIRE(r.soundingNotes().empty());
}

TEST_CASE("MelodyAssistant -- changer de mode ou reset ne laisse aucune note", "[assist]")
{
    Rig r;
    r.assistant.setConfig(Mode::Chord, kA, Scale::Minor);
    r.on(57);
    r.assistant.setConfig(Mode::Motif, kA, Scale::Minor);
    r.run(256);
    REQUIRE(r.soundingNotes().empty());
    r.on(57);
    r.run(256);
    REQUIRE_FALSE(r.soundingNotes().empty());
    r.assistant.requestReset();
    r.run(48000);
    REQUIRE(r.soundingNotes().empty());
}

TEST_CASE("MelodyAssistant -- changer de tonalite accord tenu relache les bonnes notes", "[assist]")
{
    Rig r;
    r.assistant.setConfig(Mode::Chord, kA, Scale::Minor);
    r.on(57);
    r.assistant.setConfig(Mode::Chord, 0, Scale::Major);
    r.off(57);
    REQUIRE(r.soundingNotes().empty());
}

TEST_CASE("MelodyAssistant -- plus de notes tenues que la capacite", "[assist]")
{
    Rig r;
    r.assistant.setConfig(Mode::Chord, kA, Scale::Minor);
    for (int n = 30; n < 60; ++n) r.on(n);
    for (int n = 30; n < 60; ++n) r.off(n);
    REQUIRE(r.soundingNotes().empty());
}

TEST_CASE("MelodyAssistant -- motif, transport arrete", "[assist]")
{
    for (int block : { 64, 256, 1000, 20000 })
    {
        Rig r;
        r.assistant.setConfig(Mode::Motif, kA, Scale::Minor);
        r.on(57);
        r.run(16 * 6000 + 1, block);
        const auto ons = r.ons();
        const std::vector<int>     notes { 57, 64, 60, 57, 64, 69, 59, 57 };
        const std::vector<int64_t> steps { 0, 3, 6, 8, 10, 12, 14, 16 };
        REQUIRE(ons.size() == notes.size());
        for (std::size_t i = 0; i < notes.size(); ++i)
        {
            REQUIRE(ons[i].note == notes[i]);
            REQUIRE(ons[i].time == steps[i] * 6000);
        }
        r.off(57);
        REQUIRE(r.soundingNotes().empty());
        const auto count = r.events.size();
        r.run(48000, block);
        REQUIRE(r.events.size() == count);
    }
}

TEST_CASE("MelodyAssistant -- motif aere : deux mesures, avec des silences", "[assist]")
{
    Rig r;
    r.assistant.setConfig(Mode::SparseMotif, kA, Scale::Minor);
    r.on(57);
    r.run(32 * 6000 + 1);
    const auto ons = r.ons();
    const std::vector<int>     notes { 57, 60, 64, 57, 69, 57 };
    const std::vector<int64_t> steps { 0, 6, 10, 19, 22, 32 };
    REQUIRE(ons.size() == notes.size());
    for (std::size_t i = 0; i < notes.size(); ++i)
    {
        REQUIRE(ons[i].note == notes[i]);
        REQUIRE(ons[i].time == steps[i] * 6000);
    }
    r.off(57);
    REQUIRE(r.soundingNotes().empty());
}

TEST_CASE("MelodyAssistant -- motif cale sur la grille en lecture", "[assist]")
{
    Rig r;
    r.transport.play();
    r.assistant.setConfig(Mode::Motif, kA, Scale::Minor);

    SECTION("jouee juste apres un pas")
    {
        r.run(6000 * 4 + 500);
        r.on(57);
        r.run(6000 * 4);
        REQUIRE(r.ons()[0].time == 6000 * 4 + 500);
        REQUIRE(r.ons()[0].note == 57);
        REQUIRE(r.ons()[1].time == 6000 * 6);    // tierce du pas 6 de la mesure
        REQUIRE(r.ons()[1].note == 60);
    }
    SECTION("jouee juste avant un pas : compte pour ce pas")
    {
        r.run(6000 * 4 - 500);
        r.on(57);
        r.run(6000 * 4);
        REQUIRE(r.ons()[0].time == 6000 * 4 - 500);
        REQUIRE(r.ons()[1].time == 6000 * 6);
    }
    SECTION("juste avant un pas qui a deja une note : pas de doublon")
    {
        r.run(6000 * 3 - 500);
        r.on(57);
        r.run(6000 * 3 + 501);
        REQUIRE(r.ons().size() == 2);
        REQUIRE(r.ons()[1].time == 6000 * 6);
    }
    SECTION("quel que soit l'appui, la mesure suivante est la meme")
    {
        for (int press = 0; press < 16; ++press)
        {
            Rig p;
            p.transport.play();
            p.assistant.setConfig(Mode::Motif, kA, Scale::Minor);
            p.run(6000 * press + 1000);
            p.on(57);
            p.run(6000 * (32 - press) - 1000);
            std::vector<int64_t> bar;
            for (const auto& e : p.ons())
                if (e.time >= 6000 * 16) bar.push_back(e.time / 6000 - 16);
            REQUIRE(bar == std::vector<int64_t>{ 0, 3, 6, 8, 10, 12, 14 });
        }
    }
    SECTION("motif aere : cale sur deux mesures")
    {
        r.assistant.setConfig(Mode::SparseMotif, kA, Scale::Minor);
        r.run(6000 * 17);
        r.on(57);
        r.run(6000 * 16);
        REQUIRE(r.ons()[1].time == 6000 * 19);
        REQUIRE(r.ons()[2].time == 6000 * 22);
        REQUIRE(r.ons()[3].time == 6000 * 32);
    }
    SECTION("swing : pas impairs decales, aucune note perdue")
    {
        r.swing = 0.5f;
        r.on(57);
        r.run(6000 * 16);
        REQUIRE(r.ons().size() == 7);
        REQUIRE(r.ons()[1].time == 6000 * 3 + 3000);
        REQUIRE(r.ons()[2].time == 6000 * 6);
    }
}

TEST_CASE("MelodyAssistant -- motif suit la note et revient a la precedente", "[assist]")
{
    Rig r;
    r.assistant.setConfig(Mode::Motif, kA, Scale::Minor);
    r.on(57);
    r.run(6000);
    r.on(60);
    r.run(256);
    REQUIRE(r.ons().back().note == 60);
    r.off(60);
    r.run(6000 * 3);
    REQUIRE(r.ons().back().note == 64);   // quinte de La, a nouveau
    r.off(57);
    REQUIRE(r.soundingNotes().empty());
}

TEST_CASE("MelodyAssistant -- BPM, play et stop pendant une note tenue", "[assist]")
{
    Rig r;
    r.transport.play();
    r.assistant.setConfig(Mode::Motif, kA, Scale::Minor);
    r.on(57);
    r.run(6000 * 40);
    for (double bpm : { 60.0, 180.0 })
    {
        r.transport.setBpm(bpm);
        const auto before = r.ons().size();
        const auto oneBar = static_cast<int64_t>(r.transport.snapshot().samplesPerStep * 16);
        r.run(oneBar);
        const auto played = r.ons().size() - before;
        REQUIRE((played >= 6 && played <= 8));   // ni silence ni rafale
    }
    r.transport.stop();
    r.run(6000);
    r.transport.play();
    r.run(6000);
    r.off(57);
    REQUIRE(r.soundingNotes().empty());
}

TEST_CASE("MelodyAssistant -- continuer prolonge la phrase, finit sur la tonique", "[assist]")
{
    for (bool playing : { false, true })
        for (int block : { 64, 441, 5000 })
        {
            Rig r;
            if (playing) r.transport.play();
            r.assistant.setConfig(Mode::Continue, kA, Scale::Minor);
            r.run(0);
            for (int note : { 57, 60, 62 })          // La Do Re, un temps chacune
            {
                r.on(note);
                r.run(6000 * 2, block);
                r.off(note);
                r.run(6000 * 2, block);
            }
            REQUIRE(r.ons().size() == 3);
            r.run(6000 * 16 * 6, block);

            const auto ons = r.ons();
            const std::vector<int> notes { 57, 60, 62,   60, 64, 65,   57, 53, 52,
                                           59, 62, 64,   57, 60, 57 };
            REQUIRE(ons.size() == notes.size());
            for (std::size_t i = 0; i < notes.size(); ++i)
            {
                REQUIRE(ons[i].note == notes[i]);
                const auto expected = static_cast<int64_t>(i / 3 * 16 + i % 3 * 4) * 6000;
                REQUIRE(ons[i].time == expected);
            }
            REQUIRE(r.soundingNotes().empty());
        }
}

TEST_CASE("MelodyAssistant -- continuer : rejouer reprend la main", "[assist]")
{
    Rig r;
    r.transport.play();
    r.assistant.setConfig(Mode::Continue, kA, Scale::Minor);
    r.on(57); r.run(6000 * 2); r.off(57);
    r.run(6000 * 15);
    REQUIRE(r.ons().size() == 2);                    // la suite a commence
    r.on(64);
    REQUIRE(r.soundingNotes() == std::vector<int>{ 64 });
    r.run(6000 * 40);
    REQUIRE(r.soundingNotes() == std::vector<int>{ 64 });   // rien tant que la note est tenue
    r.off(64);
    r.run(6000 * 16 * 6);
    for (const auto& e : r.ons())
        REQUIRE(MelodyAssistant::snapToScale(e.note, kA, Scale::Minor) == e.note);
    REQUIRE(r.soundingNotes().empty());
}

TEST_CASE("MelodyAssistant -- continuer : jeu au hasard, dans la gamme et sans note bloquee", "[assist]")
{
    unsigned seed = 1;
    const auto rnd = [&seed](int n) { seed = seed * 1103515245u + 12345u; return static_cast<int>((seed >> 16) % static_cast<unsigned>(n)); };
    for (int root = 0; root < 12; ++root)
        for (auto scale : { Scale::Major, Scale::Minor, Scale::Dorian })
        {
            Rig r;
            r.swing = 0.4f;
            r.assistant.setConfig(Mode::Continue, root, scale);
            std::vector<int> held;
            for (int i = 0; i < 150; ++i)
            {
                const int what = rnd(20);
                if (what < 9)       { const int n = rnd(127) + 1;
                                      if (std::find(held.begin(), held.end(), n) == held.end()) { held.push_back(n); r.on(n); } }
                else if (what < 17) { if (! held.empty()) { r.off(held.back()); held.pop_back(); } }
                else if (what == 17) r.transport.play();
                else if (what == 18) r.transport.stop();
                else                 r.transport.setBpm(60 + rnd(120));
                r.run(rnd(3) == 0 ? rnd(200000) : rnd(9000), 1 + rnd(2000));
            }
            for (int n : held) r.off(n);
            r.run(48000 * 40, 1024);
            REQUIRE(r.soundingNotes().empty());
            for (const auto& e : r.ons())
                REQUIRE(MelodyAssistant::snapToScale(e.note, root, scale) == e.note);
        }
}

TEST_CASE("MelodyAssistant -- continuer : la suite part toujours du premier temps", "[assist]")
{
    // Derniere note relachee a divers moments.
    for (int release : { 5, 12, 15, 16, 17 })
        for (int shift : { -1000, 0, 1000 })
        {
            Rig r;
            r.transport.play();
            r.assistant.setConfig(Mode::Continue, kA, Scale::Minor);
            r.on(57);
            r.run(6000 * release + shift);
            r.off(57);
            r.run(6000 * 17);
            REQUIRE(r.ons().size() >= 2);
            REQUIRE(r.ons()[1].note == 60);                       // la tierce, premiere note de la suite
            REQUIRE(r.ons()[1].time >= 6000 * 16);
            REQUIRE(r.ons()[1].time <= 6000 * 17 + 1000);
        }
}

TEST_CASE("MelodyAssistant -- continuer : phrase a cheval sur la mesure gardee entiere", "[assist]")
{
    Rig r;
    r.transport.play();
    r.assistant.setConfig(Mode::Continue, kA, Scale::Minor);
    r.run(6000 * 8);
    r.on(57); r.run(6000 * 4); r.off(57);
    r.run(6000 * 6);                                 // deborde sur la mesure suivante
    r.on(60); r.run(6000 * 4); r.off(60);
    r.run(6000 * 36);
    const auto ons = r.ons();
    REQUIRE(ons[ons.size() - 1].note == 60);         // La transpose a la tierce, pas 8 de la suite (48)
    REQUIRE(ons[ons.size() - 1].time == 6000 * 56);
    REQUIRE(ons.size() == 3);
}

TEST_CASE("MelodyAssistant -- continuer : jeu lent a la souris, la suite attend la fin", "[assist]")
{
    // 128 BPM, une note toutes les 0,4 a 1 s : la phrase passe plusieurs mesures.
    for (double gap : { 0.4, 0.6, 0.8, 1.0 })
        for (int startMs = 0; startMs < 1900; startMs += 100)
        {
            Rig r;
            r.transport.setBpm(128);
            r.transport.play();
            r.assistant.setConfig(Mode::Continue, kA, Scale::Minor);
            r.run(48LL * startMs, 480);
            const std::vector<int> played { 57, 60, 64, 62 };
            for (int note : played)
            {
                r.on(note);
                r.run(48000 / 5, 480);
                r.off(note);
                r.run(static_cast<int64_t>(48000 * (gap - 0.2)), 480);
            }
            REQUIRE(r.ons().size() == played.size());      // rien ne s'est intercale
            r.run(48000 * 25, 480);
            // Deux passages au moins, avec toutes les notes ; premier : a la tierce.
            const auto ons = r.ons();
            REQUIRE(ons.size() >= 3 * played.size());
            REQUIRE(ons[4].note == 60);
            REQUIRE(ons[5].note == 64);
            REQUIRE(ons[6].note == 67);
            REQUIRE(ons[7].note == 65);
            REQUIRE(ons.back().note % 12 == kA);
            REQUIRE(r.soundingNotes().empty());
        }
}
