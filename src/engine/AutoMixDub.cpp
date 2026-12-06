#include "engine/AutoMixDub.h"
#include <cstring>
#include <algorithm>

namespace engine {

// ─── Cibles de gain par rôle (dB, relatif au kick = 0) ──────────────────────
float AutoMixDub::roleTargetDb(SlotRole role) noexcept
{
    switch (role) {
        case SlotRole::Kick:    return  0.f;
        case SlotRole::Bass:    return -2.f;
        case SlotRole::Snare:   return -4.f;
        case SlotRole::Perc:    return -4.f;
        case SlotRole::Melodic: return -8.f;
        case SlotRole::Pad:     return -12.f;
        case SlotRole::Fx:      return -10.f;
        case SlotRole::Loop:    return -6.f;
        case SlotRole::Drum:    return -4.f;
        case SlotRole::Unknown: return  0.f;   // neutre
        default:                return  0.f;
    }
}

// ─── Sends statiques par rôle (règle 4 simplifiée) ──────────────────────────
float AutoMixDub::roleStaticDelaySend(SlotRole role) noexcept
{
    switch (role) {
        case SlotRole::Snare:   return 0.25f;
        case SlotRole::Perc:    return 0.25f;
        case SlotRole::Melodic: return 0.15f;
        default:                return 0.f;
    }
}

// ─── prepare ─────────────────────────────────────────────────────────────────
void AutoMixDub::prepare(float sampleRate) noexcept
{
    sampleRate_  = sampleRate;

    // Constante de temps : 300 ms gains (slow ride), 120 ms sends
    gainTauCoef_  = tauToCoef(300.f, sampleRate);
    delayTauCoef_ = tauToCoef(120.f, sampleRate);

    // Sidechain : attack 5 ms, release 120 ms
    attackCoef_   = tauToCoef(5.f,   sampleRate);
    releaseCoef_  = tauToCoef(120.f, sampleRate);

    kickEnv_        = 0.f;
    globalTrimDb_.store(0.f, std::memory_order_relaxed);
    limiterAccumSec_.store(0.f, std::memory_order_relaxed);

    // K-weighting BS.1770 : high-shelf +4 dB @ 1500 Hz + high-pass 100 Hz
    kCoeff_[0] = mix::makeHighShelf(1500.f, 4.f, sampleRate);
    kCoeff_[1] = mix::makeHP(100.f, sampleRate);

    kickRmsHeld_   = 0.f;
    kickHoldDecay_ = std::exp(-0.05f / 4.f);  // τ=4s, appel toutes les 50 ms

    for (int s = 0; s < kMaxSlots; ++s) {
        features_[s].rms.store(0.f, std::memory_order_relaxed);
        features_[s].peak.store(0.f, std::memory_order_relaxed);
        features_[s].energyLow = 0.f;
        currentGainLin_[s].store(1.f, std::memory_order_relaxed);
        currentDelaySend_[s]  = 0.f;
        lastDecisionDb_[s]    = 0.f;
        rmsEma_[s]            = 0.f;
        peakHold_[s]          = 0.f;
        dubSendOverride_[s]   = {};
        dubSendActive_[s]     = false;
        kState_[s][0]         = {};
        kState_[s][1]         = {};
        preArmedDb_    [s].store(0.f,   std::memory_order_relaxed);
        preArmedActive_[s].store(false, std::memory_order_relaxed);
    }
    targets_ = {};
    for (int s = 0; s < kMaxSlots; ++s)
        targets_.delayDb[s] = -120.f;   // silence par défaut (0 dB = unity ≠ no send)
}

// ─── updateFeatures ──────────────────────────────────────────────────────────
void AutoMixDub::updateFeatures(int slot,
                                 const float* outL, const float* outR,
                                 int numFrames) noexcept
{
    if (slot < 0 || slot >= kMaxSlots) return;

    float sumSq = 0.f, peak = 0.f;
    for (int i = 0; i < numFrames; ++i) {
        const float raw = (outL[i] + outR[i]) * 0.5f;

        // Peak sur signal brut (non filtré)
        const float absRaw = raw < 0.f ? -raw : raw;
        if (absRaw > peak) peak = absRaw;

        // K-weighting BS.1770 (DF2T) : 2 biquads en série
        float km = raw;
        { auto& st = kState_[slot][0]; const auto& c = kCoeff_[0];
          const float y = c.b0*km + c.b1*st.x1 + c.b2*st.x2 - c.a1*st.y1 - c.a2*st.y2;
          st.x2=st.x1; st.x1=km; st.y2=st.y1; st.y1=y; km=y; }
        { auto& st = kState_[slot][1]; const auto& c = kCoeff_[1];
          const float y = c.b0*km + c.b1*st.x1 + c.b2*st.x2 - c.a1*st.y1 - c.a2*st.y2;
          st.x2=st.x1; st.x1=km; st.y2=st.y1; st.y1=y; km=y; }
        sumSq += km * km;
    }

    // EMA énergétique τ≈800 ms, α recalculé par bloc (robuste si taille de bloc variable)
    if (numFrames > 0 && sampleRate_ > 0.f) {
        const float alpha = std::exp(-static_cast<float>(numFrames) / (0.8f * sampleRate_));
        const float blockAvgSq = sumSq / static_cast<float>(numFrames);
        rmsEma_[slot] = alpha * rmsEma_[slot] + (1.f - alpha) * blockAvgSq;
        features_[slot].rms.store(std::sqrt(rmsEma_[slot]), std::memory_order_relaxed);
    }
    // Peak-hold avec release exponentiel ~400 ms.
    const float decay = (numFrames > 0 && sampleRate_ > 0.f)
        ? std::exp(-static_cast<float>(numFrames) / (0.4f * sampleRate_))
        : 0.99f;
    peakHold_[slot] = (peak > peakHold_[slot]) ? peak : peakHold_[slot] * decay;
    features_[slot].peak.store(peakHold_[slot], std::memory_order_relaxed);
}

// ─── computeTargets (thread de mix, 50 ms) ────────────────────────────────
void AutoMixDub::computeTargets(const SlotRole roles[kMaxSlots]) noexcept
{
    // Référence kick : peak-hold τ=4 s — stable entre les coups, invalidée si kick absent
    float kickRms = 0.f;
    bool  kickPresent = false;
    for (int s = 0; s < kMaxSlots; ++s) {
        const float r = features_[s].rms.load(std::memory_order_relaxed);
        if (roles[s] == SlotRole::Kick && r > kickRms) { kickRms = r; kickPresent = true; }
    }
    if (kickPresent && kickRms > 0.f)
        kickRmsHeld_ = (kickRms > kickRmsHeld_) ? kickRms : kickRmsHeld_ * kickHoldDecay_;
    else if (!kickPresent)
        kickRmsHeld_ = 0.f;  // kick muté/absent → invalider la référence
    const float kickRef = kickRmsHeld_;

    SpinLock::ScopedLockType scoped(targetsLock_);
    for (int s = 0; s < kMaxSlots; ++s) {
        // ─ Règle 1 : gain staging
        float targetDb = roleTargetDb(roles[s]) + globalTrimDb_.load(std::memory_order_relaxed);

        const float sRms = features_[s].rms.load(std::memory_order_relaxed);
        if (kickRef > 0.f && sRms > 0.f) {
            // Correction pour atteindre la cible relative
            const float currentRelDb = 20.f * std::log10(sRms / kickRef);
            const float error        = targetDb - currentRelDb;
            // Borner : coupe jusqu'à −9 dB, boost max +9 dB (spec T-MX6/8)
            float corrDb = std::clamp(error, -9.f, 9.f);
            corrDb *= authority_.load(std::memory_order_relaxed);

            // Plafond absolu : peak × gain_cible ≤ −6 dBFS (0.5f).
            // Évite qu'un boost AutoMix sature un sample déjà loud.
            const float peakVal = features_[s].peak.load(std::memory_order_relaxed);
            if (peakVal > 0.f) {
                const float ceilDb = 20.f * std::log10(0.5f / peakVal);
                corrDb = std::min(corrDb, ceilDb);
            }

            // Hystérésis 3 dB : ne changer que si l'écart dépasse 3 dB
            if (std::abs(corrDb - lastDecisionDb_[s]) > 3.f) {
                targets_.gainDb[s]  = corrDb;
                lastDecisionDb_[s]  = corrDb;
            }
            // sinon on garde la décision précédente (hystérésis)
        } else {
            // Silence : si pré-amorcé (slot entrant), utiliser la cible role-based
            if (preArmedActive_[s].load(std::memory_order_acquire)) {
                const float db = preArmedDb_[s].load(std::memory_order_relaxed);
                targets_.gainDb[s]  = db;
                lastDecisionDb_[s]  = db;
                preArmedActive_[s].store(false, std::memory_order_release);
            } else {
                targets_.gainDb[s]  = 0.f;
                lastDecisionDb_[s]  = 0.f;
            }
        }

        // ─ Règle 4 simplifiée : sends statiques
        const float sendLinear = roleStaticDelaySend(roles[s]);
        targets_.delayDb[s] = (sendLinear > 0.f)
            ? 20.f * std::log10(sendLinear)
            : -120.f;
    }
}

// ─── preArmEntering ──────────────────────────────────────────────────────────
void AutoMixDub::preArmEntering(int slot, SlotRole role) noexcept
{
    if (slot < 0 || slot >= kMaxSlots) return;
    const float db = roleTargetDb(role);
    currentGainLin_[slot].store(std::pow(10.f, db / 20.f), std::memory_order_relaxed);
    preArmedDb_    [slot].store(db,   std::memory_order_relaxed);
    preArmedActive_[slot].store(true, std::memory_order_release);
}

// ─── advanceKickEnv ──────────────────────────────────────────────────────────
float AutoMixDub::advanceKickEnv(float kickSample) noexcept
{
    const float abs = kickSample < 0.f ? -kickSample : kickSample;
    if (abs > kickEnv_)
        kickEnv_ = attackCoef_  * kickEnv_ + (1.f - attackCoef_)  * abs;
    else
        kickEnv_ = releaseCoef_ * kickEnv_ + (1.f - releaseCoef_) * abs;
    return kickEnv_;
}

// ─── applySidechain ──────────────────────────────────────────────────────────
void AutoMixDub::applySidechain(int slot, SlotRole role,
                                 float kickEnv,
                                 float* outL, float* outR,
                                 int numFrames) noexcept
{
    // Uniquement BASS et PAD sont affectés (règle 3)
    if (role != SlotRole::Bass && role != SlotRole::Pad) return;

    // Réduction max : −4 dB = facteur 0.631
    static constexpr float kMaxReductionDb = 4.f;
    // gain = 1 - kickEnv * (1 - 10^(-kMaxReductionDb/20))
    const float minGain = std::pow(10.f, -kMaxReductionDb / 20.f);  // ≈ 0.631
    const float gain    = 1.f - kickEnv * (1.f - minGain);

    for (int i = 0; i < numFrames; ++i) {
        outL[i] *= gain;
        outR[i] *= gain;
    }
}

// ─── advanceGainRamp ─────────────────────────────────────────────────────────
float AutoMixDub::advanceGainRamp(int slot, int numFrames) noexcept
{
    if (slot < 0 || slot >= kMaxSlots) return 1.f;

    float targetLin;
    {
        SpinLock::ScopedLockType scoped(targetsLock_);
        targetLin = std::pow(10.f, targets_.gainDb[slot] / 20.f);
    }
    // Rampe exponentielle : coef^numFrames pour avancer d'un bloc
    const float alpha = std::pow(gainTauCoef_, static_cast<float>(numFrames));
    const float prev  = currentGainLin_[slot].load(std::memory_order_relaxed);
    const float next  = alpha * prev + (1.f - alpha) * targetLin;
    currentGainLin_[slot].store(next, std::memory_order_relaxed);
    return next;
}

// ─── scheduleSendRamp ────────────────────────────────────────────────────────
void AutoMixDub::scheduleSendRamp(int slot, float toValue, int durSamples) noexcept
{
    if (slot < 0 || slot >= kMaxSlots) return;
    dubSendOverride_[slot] = { currentDelaySend_[slot],
                               std::clamp(toValue, 0.f, 1.f),
                               std::max(1, durSamples) };
    dubSendActive_[slot] = true;
}

// ─── advanceDelayRamp ────────────────────────────────────────────────────────
float AutoMixDub::advanceDelayRamp(int slot, int numFrames) noexcept
{
    if (slot < 0 || slot >= kMaxSlots) return 0.f;

    if (dubSendActive_[slot]) {
        SendRampOverride& ovr = dubSendOverride_[slot];
        const int consumed = std::min(ovr.durLeft, numFrames);
        if (consumed > 0) {
            const float frac = static_cast<float>(consumed) / static_cast<float>(ovr.durLeft);
            ovr.current += (ovr.target - ovr.current) * frac;
            ovr.durLeft -= consumed;
        }
        if (ovr.durLeft <= 0) {
            ovr.current = ovr.target;
            dubSendActive_[slot] = false;
        }
        currentDelaySend_[slot] = ovr.current;
        return currentDelaySend_[slot];
    }

    float targetLin;
    {
        SpinLock::ScopedLockType scoped(targetsLock_);
        targetLin = (targets_.delayDb[slot] > -110.f)
            ? std::pow(10.f, targets_.delayDb[slot] / 20.f)
            : 0.f;
    }
    const float alpha = std::pow(delayTauCoef_, static_cast<float>(numFrames));
    currentDelaySend_[slot] = alpha * currentDelaySend_[slot]
                            + (1.f - alpha) * targetLin;
    return currentDelaySend_[slot];
}

// ─── notifyLimiterReduction (règle 6) ────────────────────────────────────────
void AutoMixDub::notifyLimiterReduction(float gainReductionDb) noexcept
{
    const float kFrameSec = static_cast<float>(512) / sampleRate_;  // ≈ bloc

    if (gainReductionDb > 3.f) {
        float accum = limiterAccumSec_.load(std::memory_order_relaxed) + kFrameSec;
        if (accum > 2.f) {
            float trim = globalTrimDb_.load(std::memory_order_relaxed) - 1.f;
            globalTrimDb_.store(trim, std::memory_order_relaxed);
            accum = 0.f;
        }
        limiterAccumSec_.store(accum, std::memory_order_relaxed);
    } else {
        limiterAccumSec_.store(0.f, std::memory_order_relaxed);
    }
    // Limiter le trim global (pas de sur-compensation)
    float trim = globalTrimDb_.load(std::memory_order_relaxed);
    trim = std::clamp(trim, -12.f, 0.f);
    globalTrimDb_.store(trim, std::memory_order_relaxed);
}

} // namespace engine
