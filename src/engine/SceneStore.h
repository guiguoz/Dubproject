#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <string>

#include "engine/Sequencer.h"    // kMaxSlots, kMaxSteps
#include "engine/SlotPlayer.h"   // PlayMode, SlotRole

namespace engine {

static constexpr int kMaxScenes = 8;

// ─────────────────────────────────────────────────────────────────────────────
// SlotConfig — configuration complète d'un slot.
// ─────────────────────────────────────────────────────────────────────────────
struct SlotConfig {
    std::string filePath;
    PlayMode    mode       = PlayMode::OneShot;
    float       gain       = 1.0f;
    float       userGain   = 1.0f;   // contrôle manuel UI (prioritaire sur gain si > 0)
    float       timeRatio  = 1.0f;
    float       semitones  = 0.0f;
    int         loopBeats  = 0;
    int         trimStart  = 0;
    int         trimEnd    = 0;      // 0 = jusqu'à la fin
    float       delaySend  = 0.0f;   // envoi au bus dub delay
    SlotRole    role        = SlotRole::Unknown; // Unknown = pas encore analysé / neutre
    bool        isRoleManual = false;            // vrai si posé manuellement par l'utilisateur
    bool        active      = false;
    bool        muted       = false;
};

// ─────────────────────────────────────────────────────────────────────────────
// SceneData — snapshot complet d'une scène.
// Combine le moteur V2 (SlotConfig) + état UI (steps, serum, dubDelay).
// ─────────────────────────────────────────────────────────────────────────────
struct SceneData {
    SlotConfig  slots[kMaxSlots];
    std::array<bool, kMaxSlots> isGainManual = {};
    bool        isSerumGainManual = false;
    int         bpm            = 120;
    std::string name;

    // ── Patterns pas à pas (UI) ──────────────────────────────────────────────
    std::array<std::array<bool, 512>, kMaxSlots> steps     = {};
    std::array<int, kMaxSlots>                   trackBarCounts = {1,1,1,1,1,1,1,1,1};

    // ── Serum ────────────────────────────────────────────────────────────────
    float        serumGain       = 1.0f;
    std::string  serumState;          // preset state (base64)
    std::string  serumPresetName;     // nom affiché

    // ── Dub Delay par scène ──────────────────────────────────────────────────
    float        dubDelayFeedback = 0.40f;
    float        dubDelayWet      = 0.28f;
    float        dubDelayTone     = 0.50f;
    float        dubDelayDrive    = 0.15f;

    std::array<int, kMaxSlots> playModeOverrides = {-1,-1,-1,-1,-1,-1,-1,-1,-1}; // -1=auto, 0=OneShot, 1=Free, 2=LoopSync
    bool         used             = false;

    // ── Héritage de scène (v26) ──────────────────────────────────────────────
    // true = la scène fait autorité pour ce slot (Own) ; false = hérite de
    // l'ancêtre Own le plus proche (Inherit, défaut pour les nouvelles scènes).
    std::array<bool, kMaxSlots> slotOwnership = {};
    // true = la scène fait autorité pour ses paramètres dub delay ; false = hérite.
    bool         sceneOwned      = false;

    // Dérivé du contenu réel — source de vérité pour l'UI et le moteur.
    // Ne pas utiliser `used` (stored) pour des décisions runtime.
    bool isUsedDerived() const noexcept {
        for (std::size_t i = 0; i < static_cast<std::size_t>(kMaxSlots); ++i) {
            if (!slots[i].filePath.empty()) return true;
            for (std::size_t s = 0; s < 512u; ++s)
                if (steps[i][s]) return true;
        }
        return false;
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// Forme du crossfade adaptatif.
// ─────────────────────────────────────────────────────────────────────────────
enum class CrossfadeCurve { Linear, EaseIn, EaseOut, Smoothstep };

// ─────────────────────────────────────────────────────────────────────────────
// DubLevel — paramètres dub delay résolus par héritage de scène.
// ─────────────────────────────────────────────────────────────────────────────
struct DubLevel {
    float feedback = 0.40f;
    float wet      = 0.28f;
    float tone     = 0.50f;
    float drive    = 0.15f;

    bool operator==(const DubLevel& o) const noexcept {
        return feedback == o.feedback && wet == o.wet
            && tone == o.tone && drive == o.drive;
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// SceneStore — stockage de 8 scènes + état transition (crossfade / morph).
//
// Thread-safety :
//   - Scènes : message thread (GUI) uniquement, snapshot par copie.
//   - pendingScene_ : atomique, écrit message thread, lu timer thread.
// ─────────────────────────────────────────────────────────────────────────────
class SceneStore {
public:
    // ── Accès aux scènes ─────────────────────────────────────────────────────

    void setScene(int idx, SceneData scene) noexcept {
        if (idx < 0 || idx >= kMaxScenes) return;
        scenes_[idx] = std::move(scene);
    }

    SceneData& getScene(int idx) noexcept {
        if (idx < 0 || idx >= kMaxScenes) return scenes_[0];
        return scenes_[idx];
    }

    const SceneData& getScene(int idx) const noexcept {
        if (idx < 0 || idx >= kMaxScenes) return scenes_[0];
        return scenes_[idx];
    }

    int numScenes() const noexcept { return kMaxScenes; }

    // ── Héritage de scène (v26) ──────────────────────────────────────────────

    // Règle canonique d'activation (partagée avec syncV2SceneImpl).
    static bool computeSlotActive(const SceneData& sc, std::size_t si) noexcept
    {
        if (sc.slots[si].filePath.empty()) return false;
        const int numSteps = std::min(512, sc.trackBarCounts[si] * 16);
        for (int st = 0; st < numSteps; ++st)
            if (sc.steps[si][static_cast<std::size_t>(st)]) return true;
        return false;
    }

    // Retourne le contenu résolu de la scène idx.
    // Pour chaque slot en Inherit, remonte vers l'ancêtre Own le plus proche
    // (j < idx). Si aucun ancêtre ne possède le slot, retourne les défauts.
    // active est RECALCULÉ (jamais copié). Pure : ne modifie pas le store.
    SceneData resolveScene(int idx) const noexcept
    {
        if (idx < 0 || idx >= kMaxScenes) return {};
        SceneData result = scenes_[static_cast<std::size_t>(idx)];

        for (int s = 0; s < kMaxSlots; ++s)
        {
            const std::size_t su = static_cast<std::size_t>(s);
            if (result.slotOwnership[su]) continue;  // Own : contenu conservé

            // Chercher l'ancêtre Own le plus proche (j < idx)
            bool found = false;
            for (int j = idx - 1; j >= 0; --j)
            {
                if (scenes_[static_cast<std::size_t>(j)].slotOwnership[su])
                {
                    const auto& src = scenes_[static_cast<std::size_t>(j)];
                    result.slots[su]              = src.slots[su];
                    result.steps[su]              = src.steps[su];
                    result.trackBarCounts[su]     = src.trackBarCounts[su];
                    result.playModeOverrides[su]  = src.playModeOverrides[su];
                    found = true;
                    break;
                }
            }
            if (!found)
            {
                result.slots[su]              = SlotConfig{};
                result.steps[su].fill(false);
                result.trackBarCounts[su]     = 1;
                result.playModeOverrides[su]  = -1;
            }
        }

        // Phase 2 : recalcul de active pour tous les slots
        for (int s = 0; s < kMaxSlots; ++s)
        {
            const std::size_t su = static_cast<std::size_t>(s);
            result.slots[su].active = computeSlotActive(result, su);
        }

        result.used = result.isUsedDerived();
        return result;
    }

    // Retourne les paramètres dub delay résolus pour la scène idx.
    // Remonte vers l'ancêtre sceneOwned le plus proche. Pure.
    DubLevel resolveSceneLevel(int idx) const noexcept
    {
        for (int j = idx; j >= 0; --j)
        {
            const auto& sc = scenes_[static_cast<std::size_t>(j)];
            if (sc.sceneOwned)
                return { sc.dubDelayFeedback, sc.dubDelayWet,
                         sc.dubDelayTone,     sc.dubDelayDrive };
        }
        return DubLevel{};  // défauts
    }

    // Matérialise le slot `slot` de la scène `idx` : si Inherit, pose Own et
    // copie le contenu résolu (conservatif). Idempotent si déjà Own.
    // Pose used=true (§6.2). active est inclus dans le résolu (déjà recalculé).
    void materializeSlot(int idx, int slot) noexcept
    {
        if (idx < 0 || idx >= kMaxScenes || slot < 0 || slot >= kMaxSlots) return;
        const std::size_t iu = static_cast<std::size_t>(idx);
        const std::size_t su = static_cast<std::size_t>(slot);
        if (scenes_[iu].slotOwnership[su]) return;  // déjà Own

        const SceneData resolved = resolveScene(idx);
        scenes_[iu].slots[su]             = resolved.slots[su];
        scenes_[iu].steps[su]             = resolved.steps[su];
        scenes_[iu].trackBarCounts[su]    = resolved.trackBarCounts[su];
        scenes_[iu].playModeOverrides[su] = resolved.playModeOverrides[su];
        scenes_[iu].slotOwnership[su]     = true;
        scenes_[iu].used                  = true;
    }

    // ── Navigation quantisée ─────────────────────────────────────────────────

    void setPendingScene(int idx) noexcept {
        pendingScene_.store(idx, std::memory_order_relaxed);
    }

    int consumePendingScene() noexcept {
        return pendingScene_.exchange(-1, std::memory_order_relaxed);
    }

    bool hasPendingScene() const noexcept {
        return pendingScene_.load(std::memory_order_relaxed) >= 0;
    }

    int pendingIdx() const noexcept {
        return pendingScene_.load(std::memory_order_relaxed);
    }

    // ── Crossfade adaptatif ──────────────────────────────────────────────────

    struct CrossfadeProfile { int durationMs; CrossfadeCurve curve; };

    static CrossfadeProfile chooseProfile(float from, float to) noexcept {
        constexpr float kT = 0.15f;
        const bool fHigh = (from >= kT), tHigh = (to >= kT);
        if ( fHigh && !tHigh) return { 600, CrossfadeCurve::EaseIn    };
        if (!fHigh &&  tHigh) return {  80, CrossfadeCurve::EaseOut   };
        if ( fHigh &&  tHigh) return { 250, CrossfadeCurve::Linear    };
        return                       { 350, CrossfadeCurve::Smoothstep };
    }

    void armCrossfade(const std::array<float, kMaxSlots>& startGains,
                      const std::array<float, kMaxSlots>& targetGains) noexcept
    {
        crossfade_.startGains  = startGains;
        crossfade_.targetGains = targetGains;
        crossfade_.elapsedMs   = 0;
        crossfade_.durationMs  = kDefaultCrossfadeMs;
        crossfade_.curve       = CrossfadeCurve::Linear;
        crossfade_.active      = true;
    }

    void armAdaptiveCrossfade(const std::array<float, kMaxSlots>& startGains,
                               const std::array<float, kMaxSlots>& targetGains,
                               float fromEnergy,
                               float toEnergy,
                               float startSerumGain  = 1.f,
                               float targetSerumGain = 1.f) noexcept
    {
        const auto [dur, curve] = chooseProfile(fromEnergy, toEnergy);
        crossfade_ = { true, 0, dur, curve, startGains, targetGains,
                       startSerumGain, targetSerumGain };
    }

    bool isCrossfadeActive() const noexcept { return crossfade_.active; }

    // ── Morphing PingPongDelay ───────────────────────────────────────────────

    void startDubDelayMorph(int from, int to, float durationMs = 4000.f) noexcept {
        if (from < 0 || to < 0 || from >= kMaxScenes || to >= kMaxScenes) return;
        morphState_ = { true, 0.f, durationMs, from, to, 0 };
    }

    void updateMorph() noexcept {
        if (!morphState_.active) return;
        morphState_.tickCounter += 33;
        morphState_.progress = std::clamp(
            static_cast<float>(morphState_.tickCounter) / morphState_.durationMs,
            0.f, 1.f);
        if (morphState_.progress >= 1.f)
            morphState_.active = false;
    }

    bool  isMorphing()        const noexcept { return morphState_.active; }
    float getMorphProgress()  const noexcept { return morphState_.progress; }
    void  stopMorph()               noexcept { morphState_.active = false; }
    int   getMorphFromScene() const noexcept { return morphState_.fromScene; }
    int   getMorphToScene()   const noexcept { return morphState_.toScene; }

    // ── Énergie des scènes ───────────────────────────────────────────────────

    void  setSceneEnergy(int idx, float e) noexcept {
        if (idx < 0 || idx >= kMaxScenes) return;
        sceneEnergy_[static_cast<std::size_t>(idx)] = e;
    }

    float getSceneEnergy(int idx) const noexcept {
        if (idx < 0 || idx >= kMaxScenes) return 0.f;
        return sceneEnergy_[static_cast<std::size_t>(idx)];
    }

private:
    static constexpr int kDefaultCrossfadeMs = 150;

    std::array<SceneData, kMaxScenes> scenes_ = {};
    std::atomic<int>     pendingScene_ { -1 };

    struct CrossfadeState {
        bool                      active          = false;
        int                       elapsedMs       = 0;
        int                       durationMs      = kDefaultCrossfadeMs;
        CrossfadeCurve            curve           = CrossfadeCurve::Linear;
        std::array<float, kMaxSlots> startGains   = {};
        std::array<float, kMaxSlots> targetGains  = {};
        float                     startSerumGain  = 1.f;
        float                     targetSerumGain = 1.f;
    };
    CrossfadeState crossfade_;

    struct MorphState {
        bool  active      = false;
        float progress    = 0.f;
        float durationMs  = 4000.f;
        int   fromScene   = -1;
        int   toScene     = -1;
        int   tickCounter = 0;
    };
    MorphState morphState_;

    std::array<float, kMaxScenes> sceneEnergy_ = {};
};

} // namespace engine
