#pragma once
// ─── EngineFacade — pont entre l'UI existante et le moteur V2 ────────────────
// SerumHost est injecté via setSerumHost() (reste dans src/dsp/, dépendances JUCE).

// JuceHeader d'abord : engine utilise juce (jlimit, etc.) dans des membres
// inline — ce header doit rester auto-suffisant quel que soit l'ordre des
// includes du TU appelant.
#include <JuceHeader.h>

#include <functional>
#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include <thread>
#include "engine/AudioGraph.h"
#include "engine/Transport.h"
#include "engine/ImportPipeline.h"
#include "engine/SceneStore.h"
#include "engine/SceneTransitionPlan.h"
#include "engine/TransitionEngine.h"
#include "engine/TransitionTrace.h"
#include "engine/TransitionStatus.h"
#include "engine/EventScheduler.h"
#include "engine/mix/MixState.h"
#include "engine/mix/MixWorker.h"
#include "engine/Types.h"

// Forward-declare SerumHost (JUCE dep, reste dans src/dsp/)
namespace dsp { class SerumHost; }

namespace engine {

// Callback d'analyse asynchrone (appelé sur le message thread)
using ImportCallback = std::function<void(int slot, const AnalysisResult&)>;

// Rôle effectif d'un slot — POD central pour l'UI (anti-logique dispersée).
// role : rôle réellement utilisé par le moteur (AudioGraph::roles_).
// manual : vrai si posé manuellement (jamais écrasé par ONNX/nom).
// Slot vide (pas de PCM) → { Unknown, false }.
struct SlotRoleInfo { SlotRole role = SlotRole::Unknown; bool manual = false; };

// Nom complet du rôle pour tooltip UI ("Role: Kick (auto)"). Aucune allocation.
inline const char* slotRoleDisplayName(SlotRole role) noexcept
{
    switch (role)
    {
        case SlotRole::Kick:    return "Kick";
        case SlotRole::Bass:    return "Bass";
        case SlotRole::Snare:   return "Snare";
        case SlotRole::Pad:     return "Pad";
        case SlotRole::Melodic: return "Melodic";
        case SlotRole::Perc:    return "Perc";
        case SlotRole::Fx:      return "Fx";
        case SlotRole::Loop:    return "Loop";
        case SlotRole::Drum:    return "Drum";
        default:                return "Unknown";
    }
}

// Nom court du rôle pour l'UI (indicateur permanent). Aucune allocation
// (const char*) — l'UI est le seul consommateur, jamais le thread audio.
inline const char* slotRoleShortName(SlotRole role) noexcept
{
    switch (role)
    {
        case SlotRole::Kick:    return "KICK";
        case SlotRole::Bass:    return "BASS";
        case SlotRole::Snare:   return "SNR";
        case SlotRole::Pad:     return "PAD";
        case SlotRole::Melodic: return "MEL";
        case SlotRole::Perc:    return "PRC";
        case SlotRole::Fx:      return "FX";
        case SlotRole::Loop:    return "LOOP";
        case SlotRole::Drum:    return "DRM";
        default:                return "UNK";
    }
}

// ─── EngineFacade ────────────────────────────────────────────────────────────
class EngineFacade {
public:
    EngineFacade();
    ~EngineFacade();

    JUCE_DECLARE_WEAK_REFERENCEABLE(EngineFacade)

    // ── Cycle de vie ───────────────────────────────────────────────────────────
    // Appelé depuis prepareToPlay (message thread).
    void prepare(double sampleRate, int maxBlockSize) noexcept;

    // Appelé depuis releaseResources.
    void releaseResources() noexcept;

    // Injection du SerumHost (reste dans src/dsp/, non porté).
    void setSerumHost(::dsp::SerumHost* sh) noexcept { serumHost_ = sh; }

    // ── Audio callback ─────────────────────────────────────────────────────────
    // Remplace dspPipeline_.processStereo() + stepSequencer_.process().
    // left/right : buffers float raw (de JUCE AudioBuffer::getWritePointer).
    // extInL/extInR : entrée dry (EWI/sax) à mixer (nullptr = pas d'entrée).
    // serumL/serumR : sortie Serum post-proc × serumGain (nullptr = pas de Serum).
    void processBlock(float* left, float* right, int numSamples,
                      const float* extInL = nullptr, const float* extInR = nullptr,
                      const float* serumL = nullptr, const float* serumR = nullptr,
                      float serumGain = 0.f) noexcept;

    // ── Transport ──────────────────────────────────────────────────────────────
    void play() noexcept;
    void stop() noexcept;
    bool isPlaying() const noexcept { return transport_.snapshot().playing; }
    void setBpm(float bpm) noexcept;
    float getBpm() const noexcept { return static_cast<float>(transport_.snapshot().bpm); }
    void setSwing(float swing) noexcept { swingFactor_.store(swing, std::memory_order_relaxed); }
    float getSwing() const noexcept { return swingFactor_.load(std::memory_order_relaxed); }

    // ── Slots (9 slots) ────────────────────────────────────────────────────────
    // Import asynchrone : le callback est appelé sur le message thread.
    // restoredRole != Unknown → chargement depuis projet (rôle sauvegardé, pas de re-classification).
    // restoredRole == Unknown → nouveau fichier (filename→ONNX, flag manuel effacé).
    void importSampleAsync(int slot, const std::string& filePath,
                           ImportCallback cb = nullptr,
                           int trimStart = -1, int trimEnd = -1,
                           SlotRole restoredRole = SlotRole::Unknown,
                           bool wasManual = false);

    void clearSlot(int slot) noexcept;
    void triggerSlot(int slot) noexcept;  // trigger immédiat (pad live)
    void stopSlot(int slot, bool immediate = false) noexcept;

    // Fichier + trim actuellement chargés dans le SlotPlayer (message thread
    // uniquement — stockés au lancement/achèvement de l'import).
    const std::string& slotFilePath(int slot) const noexcept;
    int slotTrimStart(int slot) const noexcept;
    int slotTrimEnd(int slot) const noexcept;

    void setSlotGain(int slot, float gain) noexcept;
    float getSlotGain(int slot) const noexcept;
    void setSlotMuted(int slot, bool muted, bool quantized = false) noexcept;
    bool isSlotMuted(int slot) const noexcept;
    void setSlotSolo(int slot, bool soloed) noexcept;
    void setSlotTransposeSemitones(int slot, float semitones) noexcept;
    void setSlotMode(int slot, PlayMode mode) noexcept;
    void setSlotRole(int slot, SlotRole role) noexcept;

    // ── État de mix persistant (étape 7 / M9) ────────────────────────────────
    // Restaure l'état de mix d'un slot (depuis un projet chargé) et l'applique
    // au runtime (gain + spatialisation SlotPlayer). Marque `applied`.
    void setSlotMixState(int slot, float gain, float pan,
                         float width, float depth) noexcept;
    // Lit l'état courant (pour la sauvegarde projet). Slots non mixés → défaut.
    mix::SlotMixState getSlotMixState(int slot) const noexcept;

    // ── Magic mix asynchrone (worker — étape 8 / M9) ──────────────────────────
    // Capture le snapshot runtime (PCM mono + rôles + scène courante) sur le
    // message thread puis exécute MixEngine::processHeuristic sur un thread
    // dédié. À la fin, applique gain/pan/width/depth au runtime (SlotPlayer) et
    // appelle onMagicMixDone sur le message thread.
    // Déclenché explicitement par l'UI (bouton ⚡) — jamais pendant renderOffline
    // (le nulltest reste inchangé).
    void triggerMagicMix() noexcept;
    // Variante chemin IA (étape 4 / M9) : mêmes captures, mais exécute
    // MixEngine::processAiMix avec les décisions du modèle ONNX (8 slots).
    // L'inférence reste côté appelant (src/dsp/, SAXFX_HAS_ONNX) ; ce worker
    // n'embarque que le post-traitement pur.
    void triggerAiMagicMix(const std::array<engine::mix::MixAiDecision, 8>& decisions) noexcept;
    // Toggle ⚡ (étape 5 / M9) : applique si le magic mix n'est pas actif,
    // revert sinon.
    void toggleMagicMix() noexcept;
    // Revert du magic mix (étape 5 / M9) : remet gain 1 + spatial neutre sur
    // tous les slots (le PCM n'est jamais modifié — invariant), efface l'état
    // persistant et déclenche le callback done. Synchrone (message thread) —
    // pas de thread worker nécessaire (aucun traitement PCM).
    void revertMagicMix() noexcept;
    bool isMagicBusy() const noexcept { return magicMixBusy_.load(); }
    bool isMagicActive() const noexcept { return magicMixActive_.load(); }
    // Vrai si le dernier magic mix a utilisé le chemin heuristique (pas l'IA ONNX).
    void setMagicMixDoneCallback(std::function<void()> cb) noexcept;
    bool didLastMixUseFallback() const noexcept { return lastMixUsedFallback_.load(std::memory_order_acquire); }

    // Contexte Serum pour le magic mix (étape 4/9 / M9). Copié au lancement du
    // worker (message thread) — le thread de mix n'y touche pas.
    // rms <= 0.02 → pas de duck. contentType SYNTH/PAD → carving EQ (chemin IA).
    void setSerumContext(float rms, float centroid, float midFrac, float highFrac,
                         engine::mix::MixContentType contentType, bool active) noexcept;

    // Types effectifs du dernier magic mix (lecture UI : tags + spatial viz).
    // Avant le premier mix : retourne le rôle courant du slot (rôle analysé ou
    // rôle de scène). Message thread uniquement.
    engine::mix::MixContentType getDetectedType(int slot) const noexcept;

    // Override manuel de type (clic droit UI) — équivalent V2 du
    // manualTypeOverride_/setTypeOverride. Appliqué à la place de la détection
    // lors du prochain mix.
    void setManualTypeOverride(int slot, int typeIndex) noexcept;

    // Rôle analysé par le moteur V2 (ImportPipeline) au dernier import du slot.
    // isSlotRoleReliable() == true quand l'analyse est fiable
    // (roleConfidence ≥ 0.75 et rôle ≠ Unknown) — dans ce cas slotRole() a la
    // priorité sur le type effectif du mix V2 lors de la sync des scènes.
    // Message thread uniquement.
    SlotRole slotRole(int slot) const noexcept;
    bool     isSlotRoleReliable(int slot) const noexcept;

    // Rôle forcé manuellement par l'utilisateur (priorité absolue, persisté dans le projet).
    // setSlotRoleManual : écrit le rôle + lève le flag manuel.
    // isSlotRoleManual  : vrai si le rôle a été posé manuellement (jamais écrasé par ONNX/nom).
    void setSlotRoleManual(int slot, SlotRole role) noexcept;
    bool isSlotRoleManual(int slot) const noexcept;

    // Applique un choix du menu rôle — MÉTHODE MOTEUR UNIQUE pour l'UI.
    // typeIndex : 0-8 = entrée du menu (= MixContentType KICK..OTHER),
    //             < 0  = Auto (retire l'override, restaure le rôle analysé).
    // Force : override mix (comme l'ancien setManualTypeOverride) + rôle
    //         effectif manuel (AudioGraph + flag). Auto : retire les deux
    //         overrides et restaure le dernier rôle auto (aucune reclassification).
    // Message thread uniquement — aucun changement sur le chemin audio.
    void setSlotRoleChoice(int slot, int typeIndex) noexcept;

    // Rôle effectif d'un slot — API centrale UI (anti-logique dispersée).
    // Lecture atomique relaxed, sans lock ni allocation :
    // message thread uniquement, jamais depuis le thread audio.
    SlotRoleInfo getSlotRoleInfo(int slot) const noexcept;

    // Métriques (thread-safe via atomics dans SlotPlayer)
    float getSlotPlayheadRatio(int slot) const noexcept;
    float getSlotOutputPeak(int slot)    const noexcept;
    bool  isSlotPlaying(int slot)        const noexcept;
    bool  isSlotLoaded(int slot)         const noexcept;
    PlayMode slotMode(int slot)          const noexcept; // mode retenu par le moteur (après modeForResult)

    // Snapshot PCM mono du slot (UI waveforms/éditeur) — message thread.
    std::vector<float> getSlotPcmSnapshot(int slot) const noexcept;
    // SR du PCM chargé (0 si vide) — pour re-trim côté UI.
    float getSlotPcmSampleRate(int slot) const noexcept;

    // Recharge le PCM d'un slot à partir d'un buffer mono (re-trim éditeur).
    // Conserve le mode courant ; arrête les voix. Message thread uniquement.
    void reloadSlotPcm(int slot, std::vector<float> mono, float sampleRate) noexcept;

    // ── Séquenceur (patterns) ──────────────────────────────────────────────────
    void setStep(int track, int step, bool active) noexcept;
    bool getStep(int track, int step) const noexcept;
    int  getTrackStepCount(int track) const noexcept;
    int  getPlayingStepCount(int track) const noexcept; // diag : readBuffer (ce que l'audio joue)
    void setTrackBarCount(int track, int bars) noexcept;
    int  getTrackBarCount(int track) const noexcept;
    void flipPatternBuffer() noexcept; // flip atomique après modification
    // Sync writePatterns_ depuis SceneStore[idx], sans toucher au triple-buffer audio.
    // À appeler dans applyScene (avant refreshStepButtons) et dans le chemin isDirectCommit.
    void syncWritePatternsFromScene(int idx) noexcept;

    // ── Scènes ─────────────────────────────────────────────────────────────────
    int  currentSceneIdx() const noexcept { return currentScene_.load(std::memory_order_relaxed); }
    void setCurrentScene(int idx) noexcept;
    void setCurrentSceneIndexOnly(int idx) noexcept { currentScene_.store(idx, std::memory_order_relaxed); }
    void requestTransition(int toScene) noexcept;
    SceneData& scene(int idx) noexcept  { return sceneStore_.getScene(idx); }

    // ── Transitions de scène ──────────────────────────────────────────────────
    // Accès aux transitions en attente et contrôle du morphing delay.
    int  pendingSceneIdx() const noexcept;           // Index scène en attente
    void setPendingScene(int idx) noexcept;          // Marquer scène pour transition
    int  consumePendingScene() noexcept;             // Consommer & appliquer transition
    bool hasPendingScene() const noexcept;           // Vérifier si transition armée
    
    bool hasPendingTransition() const noexcept;      // Transition quantisée en cours?
    void setPendingTransitionLen(int steps) noexcept; // Durée transition (steps)
    bool consumeSceneEnd() noexcept;                 // Consommer signal end-of-bar
    void clearPendingTransition() noexcept;          // Annule A→B armé (play/stop/nav arrêtée)
    
    // Morphing du delay : transitions paramétriques (feedback/wet/tone/drive).
    void startDubDelayMorph(int from, int to, float durationMs = 4000.f) noexcept;
    void updateMorphing() noexcept;
    bool isMorphing() const noexcept;
    float getMorphProgress() const noexcept;         // [0..1]
    int  getMorphFromSceneIdx() const noexcept;
    int  getMorphToSceneIdx() const noexcept;
    
    // Énergie de scène (pour crossfade adaptatif).
    void setSceneEnergy(int idx, float energy) noexcept;
    float getSceneEnergy(int idx) const noexcept;

    // ── Patterns / Sequencer (helper) ───────────────────────────────────────────
    // Préparer le buffer de pattern pour la prochaine scène (message thread).
    // Publication IMMÉDIATE — annule tout flip stagé (édition live, reset…).
    void prepareStepBuffer(const StepBuf& buf) noexcept;
    // Flip de pattern quantisé (scènes, P0 sync) : mémorise le buffer + la
    // frontière ; l'audio thread bascule exactement à la frontière dans
    // generateEvents (même sample que les GainRamps). Annulé par
    // prepareStepBuffer()/setCurrentScene()/stop()/play().
    void stageStepBufferForBoundary(const StepBuf& buf, int64_t boundarySample) noexcept;
    // Idem + recalage de phase : la scène entrante démarre sur le step 0 de son
    // pattern à `boundaryStep` (index de step global de la frontière).
    void stageStepBufferForBoundary(const StepBuf& buf, int64_t boundarySample,
                                    int64_t boundaryStep) noexcept;
    // Sample de la frontière armée (plan_.executionSample), ou -1 si aucune
    // transition armée.
    int64_t transitionExecutionSample() const noexcept;

    // ── Plan DIRECT ───────────────────────────────────────────────────────────
    // PREPARE (message) → COMMIT (audio) → CLEANUP (message)
    // Prépare le plan DIRECT A→B, précharge les ENTER, vérifie readiness.
    // Retourne true si plan prêt à être armé (tous ENTER préchargés).
    bool prepareDirectPlan(int fromIdx, int toIdx) noexcept;

    // Annule une transition DIRECT armée AVANT son COMMIT audio (message thread).
    // Idempotent : retourne false si rien n'est armé, ou si le COMMIT a déjà eu lieu.
    // Ne touche PAS la base de phase (cf. D1).
    bool cancelPendingTransition() noexcept;

    // Préflight léger : les slots ENTER de toIdx sont-ils préchargeables depuis fromIdx ?
    // Vérifie asset id + PCM déjà stagé/chargé + fichier présent. Sans décodage audio.
    bool canPrepareDirectPlan(int fromIdx, int toIdx) noexcept;

    // ── DUB modifier ──────────────────────────────────────────────────────────
    // Contrôle l'activation du modificateur DUB AUTO (throw delay sur LEAVE).
    // Auto (défaut) : activé si churn >= 5 ou continuité < 35% et churn >= 3.
    void setDubMode(DubMode mode) noexcept { dubMode_ = mode; }
    DubMode getDubMode() const noexcept { return dubMode_; }
    bool hasTransitionPlan() const noexcept { return transitionPlanValid_.load(std::memory_order_acquire); }
    const SceneTransitionPlan& transitionPlan() const noexcept { return transitionPlan_; }
    void clearTransitionPlan() noexcept { transitionPlanValid_.store(false, std::memory_order_release); transitionPlan_.valid = false; }

    // Arrêter tous les slots avec mode d'arrêt spécifié.
    void stopAllSlots(StopMode mode = StopMode::Normal) noexcept;

    // ── DubDelay (accès direct à l'objet porté) ───────────────────────────────
    fx::PingPongDelay& delay() noexcept { return graph_.delay(); }

    // ── Export Stems/Master (v28, étape 1 : placeholder 1s silence) ──────────
    // Écrit 00_Master.wav 24/48 1s silence dans outDir, notifie progress [0..1].
    // Retourne false si annulé ou erreur I/O. Worker thread uniquement.
    bool exportStemsPlaceholder(const juce::File& outDir, int sceneIdx,
                                std::atomic<bool>& cancelFlag,
                                std::function<void(float)> progressCB) noexcept;

    // Étape 2 : Stems dry — écrit 9 WAV par slot (si chargé) + Master silence
    bool exportStemsDry(const juce::File& outDir, const SceneData& scene,
                        std::atomic<bool>& cancelFlag,
                        std::function<void(float)> progressCB) noexcept;

    // ── Entrée externe (EWI/sax dry) ──────────────────────────────────────────
    // Gain du bus d'entrée dry. Rendu via graph_.processBlock(extInL/R).
    void setInputGain(float g) noexcept { graph_.setInputGain(g); }
    float getInputGain() const noexcept { return graph_.getInputGain(); }

    // ── AutoMix ────────────────────────────────────────────────────────────────
    float getMasterRms() const noexcept { return masterRms_.load(); }

    // Dose l'amplitude de correction AutoMix [0,1]. 1=±6 dB (défaut), 0=neutre.
    void  setAutoMixAuthority(float a) noexcept { graph_.autoMix().setAuthority(a); }
    float getAutoMixAuthority() const noexcept  { return graph_.autoMix().getAuthority(); }

    // Lance le thread de mix temps réel : recomputeTargets() toutes les 50 ms
    // depuis les rôles courants. Appelé depuis prepareToPlay // à arrêter dans releaseResources.
    void startMixThread() noexcept;
    void stopMixThread() noexcept;

    // ── Playhead / séquenceur (pour l'UI) ──────────────────────────────────────
    // Index du step courant (0 .. kMaxSteps-1), récupéré depuis le Transport V2.
    // Grille GLOBALE : à n'utiliser que pour des affichages absolus. Pour le
    // playhead d'une piste, utiliser getTrackStep() (tient compte du recalage de
    // phase post-transition).
    int32_t getCurrentStep() const noexcept;
    // Index du step courant DANS le pattern de la piste (0 .. n-1), avec la même
    // base de phase que l'audio → l'affichage ne peut pas diverger du son.
    int32_t getTrackStep(int track) const noexcept;
    // Phase fractionnaire du beat courant [0..∞), pour animation de playhead.
    double getCurrentPhase() const noexcept;

    // ── Diagnostics / debug ────────────────────────────────────────────────────
    // CPU callback budget : p99 < 50 % (§11.4)
    float getCpuLoadPercent() const noexcept { return cpuLoad_.load(); }

    // ── Fix P0 — STOPPED nav + Play ───────────────────────────────────────────
    // Garantit que le runtime est cohérent avec SceneDefinition[sceneIdx] AVANT Play.
    // Appelée quand transport == stopped et qu'on sélectionne une scène à jouer
    // (nav STOPPED + bouton Play). Annule les transitions STOP en cours.
    // Ne touche PAS au plan DIRECT (transitionPlanValid_).
    // File I/O sync acceptable : transport arrêté, pas d'audio glitch.
    static constexpr int kMinValidFrames = 256;  // pcm.numFrames minimum considéré valide
    void activateSceneStopped(int sceneIdx) noexcept;

    // ── Snapshot état de transition pour indicateur UI (lecture seule) ───────
    // Retourne un instantané POD des états moteur pertinents.
    // selectedScene : index de scène affiché dans l'UI (fourni par l'appelant).
    // Aucune allocation, lecture atomique uniquement. Message thread.
    TransitionStatusSnapshot getTransitionStatusSnapshot(int selectedScene) const noexcept;

    // ── Instrumentation stopped-nav silence (temporaire) ──────────────────────
    // Usage : diagStart() avant play(), diagIsReady() sondé depuis timerCallback,
    // diagReadAndClear() pour lire les compteurs accumulés sur 8 blocs post-play.
    struct DiagCounters {
        int32_t generated[kMaxSlots] {};  // Trigger events vus dans evBuf_
        int32_t handled  [kMaxSlots] {};  // Triggers où slotPlayer.isLoaded=true
        float   slotPeak [kMaxSlots] {};  // max(getSlotPeak) sur les 8 blocs
        float   masterPeak = 0.f;
        bool    loaded   [kMaxSlots] {};
        bool    muted    [kMaxSlots] {};
        float   gain     [kMaxSlots] {};
        int     teState  = 0;
        bool    hasPending = false;
        // S-C silence — extended diag
        int32_t voiceCount   [kMaxSlots] {};  // voix actives après 1er trigger
        int32_t releaseCount [kMaxSlots] {};  // events Release dans la fenêtre
        float   rampValue    [kMaxSlots] {};  // rampValue au 1er trigger
        float   effectiveGain[kMaxSlots] {};  // gain × ramp au 1er trigger
        int32_t pcmFrames    [kMaxSlots] {};  // pcm.numFrames au 1er trigger
        bool    pcmNull      [kMaxSlots] {};  // pcm vide au 1er trigger
        float   pcmMaxAbs    [kMaxSlots] {};  // max|x| 64 premières frames
        uint16_t pendingStopSnapshot = 0;     // pendingStops_ au moment de readAndClear
        float   autoMixGain    [kMaxSlots] {};  // currentGainLinear() — règle 1 AutoMix
        float   autoMixTargetDb[kMaxSlots] {};  // targetGainDb()  — cible en dB
    };
    void diagStart() noexcept;
    bool diagIsReady() const noexcept;
    DiagCounters diagReadAndClear() noexcept;
    int  transitionStateRaw() const noexcept;

private:
    // Sous-systèmes moteur
    Transport        transport_;
    AudioGraph       graph_;
    SceneStore       sceneStore_;
    TransitionEngine transition_;
    ImportPipeline   importPipeline_;
    EventScheduler   scheduler_;

    // Buffer d'événements préalloué (évite l'allocation pile dans le callback audio).
    // Dimensionné au maximum de EventScheduler (256 events).
    static constexpr int kMaxEvBuf = 256;
    EventWithOffset     evBuf_[kMaxEvBuf];

    // Sentinelle « ne pas recaler la phase » pour stageStepBufferForBoundary.
    static constexpr int64_t kKeepPhaseBase = INT64_MIN;
    int                 evCount_ = 0;

    // État — thread-safe : écrit par message thread, lu par audio thread.
    double sampleRate_    = 44100.0;
    int    maxBlockSize_  = 512;
    std::atomic<float> swingFactor_ {0.f};
    std::atomic<int>   currentScene_ {0};

    // SerumHost (non porté — reste JUCE)
    ::dsp::SerumHost* serumHost_ = nullptr;

    // Métriques thread-safe
    std::atomic<float> masterRms_ {0.f};
    std::atomic<float> cpuLoad_   {0.f};

    // État par slot (metrics, lecture depuis UI thread)
    std::atomic<bool>  slotLoaded_[kMaxSlots] {};

    // Fichier + trim chargés dans le SlotPlayer (message thread seulement).
    std::string        slotPath_  [kMaxSlots];
    int                slotTrimStart_[kMaxSlots] { 0 };
    int                slotTrimEnd_  [kMaxSlots] { -1 };

    // Valeurs pré-ARM de slotPath_/trim pour les slots ENTER : restaurées si la
    // transition est annulée avant COMMIT (cancelPendingTransition).
    // Message thread uniquement, comme slotPath_ lui-même.
    std::string        preArmPath_     [kMaxSlots];
    int                preArmTrimStart_[kMaxSlots] { 0 };
    int                preArmTrimEnd_  [kMaxSlots] { -1 };

    // Mutex par slot : sérialise la phase critique d'import (stopSlot → loadSlot)
    // pour éviter que deux imports simultanés sur le même slot corrompent le PCM.
    std::mutex         importSlotMutex_[kMaxSlots];

    // Rôle analysé par le V2 au dernier import (worker → message thread via le
    // flag slotRoleReliable_, motif release/acquire).
    std::atomic<SlotRole> slotRoleAnalyzed_[kMaxSlots];
    std::atomic<bool>  slotRoleReliable_ [kMaxSlots] { false };

    // Rôle forcé manuellement (message thread uniquement — jamais écrasé par ONNX/nom).
    bool isRoleManual_[kMaxSlots] {};

    // Dernier rôle AUTO analysé par slot (jamais écrasé par un forçage manuel) —
    // permet à setSlotRoleChoice(Auto) de restaurer sans reclassifier.
    // Écrit par le worker d'import, lu sur message thread (release/acquire, sans lock).
    std::atomic<SlotRole> slotRoleAuto_[kMaxSlots];
    std::atomic<bool>  slotRoleAutoReliable_[kMaxSlots] { false };

    // État de mix persistant par slot (étape 7 / M9) — message thread.
    mix::MixStateArray mixState_ {};

    // Worker magic mix (étape 8 / M9) : thread dédié + callback fin (message thread).
    std::atomic<bool> magicMixBusy_   {false};
    std::atomic<bool> magicMixActive_ {false};
    std::atomic<bool> lastMixUsedFallback_ {true};
    std::function<void()> magicMixDoneCb_;

    // Contexte Serum pour le magic mix (message thread — copié au lancement).
    float serumRms_      = 0.f;
    float serumCentroid_ = 0.f;
    float serumMidFrac_  = 0.f;
    float serumHighFrac_ = 0.f;
    mix::MixContentType serumContentType_ = mix::MixContentType::OTHER;

    // Types effectifs du dernier mix (message thread) + overrides manuels.
    mix::MixContentType detectedTypes_[kMaxSlots] {};
    mix::MixContentType manualOverrides_[kMaxSlots] {};
    bool manualOverrideActive_[kMaxSlots] {};

    // Solo par slot : si un slot est solo, les autres sont muets (audio thread).
    std::atomic<int32_t> soloSlot_ {-1};

    // Patterns (write side, message thread)
    TrackPattern writePatterns_[kMaxSlots];
    int          trackBars_[kMaxSlots] = {};

    // ── Transitions quantisées (Tier 1 — Phase 4a) ────────────────────────────
    // La frontière est détectée par TransitionEngine dans processBlock :
    // au passage Armed→Executing, sceneEndFlag_ est posé et pendingTransLen_
    // effacé — le signal « fin de scène » est consommé par l'UI (timer).
    std::atomic<int>  pendingScene_    { -1 };
    std::atomic<int>  pendingTransLen_ { 0 };
    std::atomic<bool> sceneEndFlag_    { false };

    // ── Plan DIRECT (PREPARE → COMMIT) ───────────────────────────────────────
    SceneTransitionPlan transitionPlan_ = {};
    std::atomic<bool>   transitionPlanValid_ {false};
    TransitionTrace     transitionTrace_ = {};
    DubMode             dubMode_         { DubMode::Auto };

    // ── Morphing PingPongDelay (Tier 2 — Phase 4a) ────────────────────────────
    struct MorphState
    {
        bool  active      = false;
        float progress    = 0.f;
        float durationMs  = 4000.f;
        int   fromScene   = -1;
        int   toScene     = -1;
        int   tickCounter = 0;
    };
    MorphState morphState_;

    // Énergie de scène (crossfade adaptatif) — message thread.
    float sceneEnergy_[kMaxScenes] {};

    // File SPSC message→audio pour triggers/stops live (bitmask 9 bits)
    std::atomic<uint16_t> pendingTriggers_{0};
    std::atomic<uint16_t> pendingStops_{0};

    // Flush du buffer delay demandé depuis message thread, exécuté en audio thread.
    std::atomic<bool> delayResetPending_{false};

    // Compteur de blocs audio (incrémenté en tête de processBlock).
    std::atomic<int64_t>  audioBlockCounter_{0};

    // Buffer entrelacé pré-alloué (évite toute allocation en audio callback)
    std::vector<float> interleavedOut_;

    // Thread de mix temps réel (50 ms) — recalcule les cibles AutoMix.
    std::thread             mixThread_;
    std::atomic<bool>       mixThreadRun_ {false};
    std::atomic<bool>       mixThreadStarted_ {false};

    void applySceneInternal(int idx) noexcept;
    // Charge un slot depuis le fichier décrit dans cfg (sync, message thread).
    // Incrémente slotGen_ avant loadSlot pour invalider tout worker en vol.
    void loadSlotFromFileSync(int slot, const SlotConfig& cfg) noexcept;

    // ── Champs diagnostics (temporaire) ───────────────────────────────────────
    // 0=idle, 1=running (compte les blocs), 2=ready (lu depuis message thread)
    std::atomic<int>     diagState_      {0};
    std::atomic<int>     diagBlocksLeft_ {0};
    // Token de génération par slot — invalide les workers en vol lors de clear/import
    std::atomic<int32_t> slotGen_  [kMaxSlots] {};

    std::atomic<int32_t> diagGen_  [kMaxSlots] {};
    std::atomic<int32_t> diagHdl_  [kMaxSlots] {};
    std::atomic<float>   diagPeak_ [kMaxSlots] {};
    std::atomic<float>   diagMasterPeak_ {0.f};

    // S-C silence — extended diag atomics
    std::atomic<int32_t> diagVoiceCount_   [kMaxSlots] {};
    std::atomic<int32_t> diagReleaseCount_ [kMaxSlots] {};
    std::atomic<float>   diagRampValueSnap_[kMaxSlots] {};
    std::atomic<float>   diagEffGainSnap_  [kMaxSlots] {};
    std::atomic<int32_t> diagPcmFrames_    [kMaxSlots] {};
    std::atomic<int32_t> diagPcmNull_      [kMaxSlots] {};
    std::atomic<float>   diagPcmMaxAbs_    [kMaxSlots] {};

    // ── Trace ring (D) — writers critiques slots ────────────────────────────
    struct TraceEvt {
        enum class Op : uint8_t {
            None=0, ClearSlot, StopSlot, LoadSlot, ImportStart, StagePcm, CommitPcm
        };
        Op       op      = Op::None;
        uint8_t  slot    = 0;
        uint32_t block   = 0;  // audioBlockCounter_ au moment de l'event
        int32_t  frames  = 0;  // pcmFrames (LoadSlot/CommitPcm uniquement)
        uint32_t assetLo = 0;  // 32 bits bas de assetId (LoadSlot uniquement)
    };
    static constexpr int kTraceRingCap = 64;  // power of 2
    TraceEvt         traceRing_[kTraceRingCap] = {};
    std::atomic<int> traceHead_{0};
    void             pushTrace(TraceEvt::Op op, int slot,
                               int frames = 0, uint32_t assetLo = 0) noexcept;
};

} // namespace engine
