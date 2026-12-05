#pragma once

#include <array>
#include <string>
#include <vector>

namespace project {

// ─────────────────────────────────────────────────────────────────────────────
// SampleConfig — one sampler slot
// ─────────────────────────────────────────────────────────────────────────────
struct SampleConfig
{
    std::string filePath;
    float gain    { 1.0f };
    bool  loop    { false };
    bool  oneShot { true };
    bool  muted   { false };   // v3
    int   gridDiv { 1 };       // v3 — GridDiv enum cast to int (legacy, unused in v4)
    bool  stepPattern[16] {};  // v4 — 16-step pattern for this slot
};

// ─────────────────────────────────────────────────────────────────────────────
// MidiMapping — one MIDI note → sampler slot binding
// ─────────────────────────────────────────────────────────────────────────────
struct MidiMapping
{
    int midiNote  { -1 };
    int slotIndex { -1 };
};

// ─────────────────────────────────────────────────────────────────────────────
// MusicContextData — master tempo + tonality detected from reference sample
// ─────────────────────────────────────────────────────────────────────────────
struct MusicContextData
{
    float bpm     { 0.f };   // 0 = not set
    int   keyRoot { -1 };    // -1 = unknown; 0=C … 11=B
    bool  isMajor { true };
    int   style   { 0 };     // SmartMixEngine::Style cast to int
};

// ─────────────────────────────────────────────────────────────────────────────
// SlotMixData — AI magic mix result for one sampler slot (v5)
// ─────────────────────────────────────────────────────────────────────────────
struct SlotMixData
{
    float gain    { 1.f };   // runtime gain multiplier
    float pan     { 0.f };   // pan [-1=L … +1=R]
    float width   { 0.f };   // stereo width [0, 1]
    float depth   { 0.f };   // spatial depth [0, 1]
    bool  applied { false }; // true = magic mix was active on this slot
};

// ─────────────────────────────────────────────────────────────────────────────
// SceneSaveData — one scene snapshot (v5)
// ─────────────────────────────────────────────────────────────────────────────
struct SceneSaveData
{
    float                                 bpm           { 120.f };
    std::array<std::string, 9>            filePaths     {};
    std::array<std::array<bool, 512>, 9>  steps         {};   // up to 32 bars × 16 steps
    std::array<float, 9>                  gains         { 1.f,1.f,1.f,1.f,1.f,1.f,1.f,1.f,1.f };
    std::array<bool, 9>                   mutes         {};
    std::array<int, 9>                    trackBarCounts{ 1,1,1,1,1,1,1,1,1 };  // v6
    std::array<int, 9>                    trimStart     { 0,0,0,0,0,0,0,0,0 };  // v7
    std::array<int, 9>                    trimEnd       { -1,-1,-1,-1,-1,-1,-1,-1,-1 };  // v7 — -1 = pas de trim
    std::array<float, 9>                  delaySends    { 0.f,0.f,0.f,0.f,0.f,0.f,0.f,0.f,0.f };  // v8
    std::array<float, 9>                  userGains     { 1.f,1.f,1.f,1.f,1.f,1.f,1.f,1.f,1.f };  // v13
    float                                 serumGain     { 1.f };                                      // v15
    std::string                           serumState;      // v18 — Serum preset state per scene (base64)
    std::string                           serumPresetName; // v18 — user-provided preset name per scene
    float                                 dubDelayFeedback { 0.40f };  // v20
    float                                 dubDelayWet      { 0.28f };  // v20
    float                                 dubDelayTone     { 0.50f };  // v20
    float                                 dubDelayDrive    { 0.15f };  // v20
    std::array<float, 9>                  pitchOffsets  {};            // v21 — semitones per slot
    std::array<int,   9>                  playModeOverrides { -1,-1,-1,-1,-1,-1,-1,-1,-1 }; // v23
    std::array<int,   9>                  slotRoles     { -1,-1,-1,-1,-1,-1,-1,-1,-1 };     // v24 — -1=Unknown (re-classifier)
    std::array<bool,  9>                  roleManual    {};                                  // v24
    std::array<bool,  9>                  slotOwnership {};       // v26 — true=Own, false=Inherit
    bool                                  sceneOwned    { false }; // v26 — true=scène propriétaire du dub delay
    std::array<int,   9>                  loopBeats     {};        // LoopSync : durée en beats (0=pas de LoopSync) — défauts corrects pour v≤26
    std::array<float, 9>                  timeRatios    { 1.f,1.f,1.f,1.f,1.f,1.f,1.f,1.f,1.f }; // bpmSample/bpmProjet
    std::array<bool,  9>                  isGainManual  {};       // v27 — true = fader manuel, AI ne l'écrase pas
    bool                                  isSerumGainManual { false }; // v27 — Serum gain manuel
    bool                                  used          { false };
};

// ─────────────────────────────────────────────────────────────────────────────
// MidiLearnEntry — one MIDI CC → parameter binding (v12)
// ─────────────────────────────────────────────────────────────────────────────
struct MidiLearnEntry
{
    int   target { -1 };   // midi::MappingTarget cast to int
    int   cc     { -1 };   // MIDI CC number [0..127]
    float min    { 0.f };
    float max    { 1.f };
};

// ─────────────────────────────────────────────────────────────────────────────
// ProjectData — full project snapshot (version 5 format)
// ─────────────────────────────────────────────────────────────────────────────
struct ProjectData
{
    int                         version     { 7 };
    std::string                 projectName { "Untitled" };
    float                       bpm         { 120.f };
    std::array<SampleConfig, 9> samples {};
    std::vector<MidiMapping>    midiMappings;
    MusicContextData            musicContext;
    // v5 — new fields
    int                              masterKeyRoot     { -1 };  // -1 = Aucune ; 0=C … 11=B
    bool                             masterKeyMajor    { true };
    // v22 — intention utilisateur persistée explicitement (ne plus la déduire de masterKeyRoot)
    bool                             masterKeySetByUser { false };
    std::array<SlotMixData, 9>       slotMix        {};        // AI mix results
    std::array<SceneSaveData, 8>     scenes         {};        // up to 8 scenes
    int                              currentScene   { 0 };
    // v11 — dub delay global bus
    bool                             dubDelayEnabled  { false };
    float                            dubDelaySend     { 0.20f };
    float                            dubDelayWet      { 0.28f };
    float                            dubDelayFeedback { 0.48f };
    float                            dubDelayTone     { 0.55f };
    float                            dubDelayDrive    { 0.15f };
    int                              dubDelayDiv      { 1 };  // GridDiv::Quarter
    // v12 — MIDI learn bindings
    std::vector<MidiLearnEntry>      midiLearnEntries;
    // v14 — Serum VST3 preset state (base64-encoded binary blob; empty = no Serum)
    std::string                      serumState;
    // v17 — Serum preset name (user-provided; empty = not set)
    std::string                      serumPresetName;
    // swing global [0..1] : 0=straight, 0.5=swing, 1.0=shuffle (absent → 0)
    float                            swing { 0.f };
    // v25 — DUB AUTO mode (0=Auto, 1=Force, 2=Disable)
    int                              dubMode { 0 };
};

} // namespace project
