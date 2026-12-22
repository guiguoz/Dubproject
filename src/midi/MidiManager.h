#pragma once

#include "MidiNoteMapper.h"

#include <JuceHeader.h>
#include <array>
#include <atomic>
#include <functional>

namespace midi {

// ─────────────────────────────────────────────────────────────────────────────
// MidiManager
//
// Listens to all active MIDI input devices via JUCE.
// Every MIDI input is enabled at startup and when plugged in later.
// Notes mapped to a slot go to the sampler via a callback (`onSamplerNote`).
// Everything meant for the synth (all EWI messages, and unmapped notes, pitch
// bend, mod wheel and aftertouch from any other device) goes through an
// AbstractFifo — lock-free between the MIDI system thread and the audio thread.
//
// EWI-specific signals captured:
//   CC 2  (breath)     → lastBreath_ atomic [0..1]
//   CC 74 (brightness) → forwarded in EWI MidiBuffer
//   PitchBend          → forwarded in EWI MidiBuffer
//   NoteOn/Off         → forwarded in EWI MidiBuffer (not routed to sampler)
// ─────────────────────────────────────────────────────────────────────────────
class MidiManager : private juce::MidiInputCallback
{
public:
    explicit MidiManager(std::function<void(int slot, bool noteOn)> onSamplerNote) noexcept;
    ~MidiManager() override;

    // Attach to the shared AudioDeviceManager and start receiving MIDI.
    void start(juce::AudioDeviceManager& deviceManager);
    void stop();

    // Delegate to the internal MidiNoteMapper.
    void setNoteMapping(int midiNote, int slotIndex) noexcept;
    int  getSlotForNote(int midiNote) const noexcept;
    void clearMappings() noexcept;

    // Inputs in use, or why none is (message thread only). Shown in the UI.
    const juce::String& deviceStatus() const noexcept { return deviceStatus_; }

    // Play the synth from the on-screen keyboard (message thread). Never triggers
    // a sampler slot, whatever the note mapping.
    void playSynth(const juce::MidiMessage& message) noexcept { pushToSynth(message); }

    // ── EWI device identification ────────────────────────────────────────────
    // Set the name of the EWI MIDI device (substring match, case-insensitive).
    // e.g. "EWI" matches "AKAI EWI USB".
    void setEwiDeviceName(const juce::String& name) noexcept;

    // ── Synth MIDI drain (audio thread) ──────────────────────────────────────
    // Drain buffered synth events (EWI + keyboard) into dest. Lock-free.
    void consumeSynthMidi(juce::MidiBuffer& dest, int numSamples) noexcept;

    // Latest CC2 breath value, updated by MIDI system thread, read by audio thread.
    float lastBreath() const noexcept
    {
        return lastBreath_.load(std::memory_order_relaxed);
    }

    // ── MIDI Learn support ───────────────────────────────────────────────────
    // Latest value [0..1] for any received CC (written MIDI thread, read GUI timer).
    float getCcValue(int cc) const noexcept
    {
        if (cc < 0 || cc >= 128) return 0.f;
        return ccLatest_[static_cast<std::size_t>(cc)].load(std::memory_order_relaxed);
    }

    // Returns the last received CC number and resets it to -1 (one-shot, acq_rel).
    // Returns -1 if no CC was received since last call.
    int getLastCC() const noexcept
    {
        return lastCC_.exchange(-1, std::memory_order_acq_rel);
    }

private:
    void handleIncomingMidiMessage(juce::MidiInput* source,
                                   const juce::MidiMessage& message) override;

    void enableNewDevices();
    void pushToSynth(const juce::MidiMessage& message) noexcept;
    bool isEwiDevice(const juce::String& deviceName) const noexcept;

    std::function<void(int slot, bool noteOn)> onSamplerNote_;
    MidiNoteMapper                                  mapper_;
    juce::AudioDeviceManager*                       deviceManager_ { nullptr };

    // EWI device name filter (set from GUI thread, read from MIDI thread).
    // Locked: replacing a juce::String while it is being read is a use-after-free.
    juce::String           ewiDeviceName_ { "EWI" };
    mutable juce::SpinLock ewiDeviceNameLock_;

    // Message thread only: inputs already seen, so that an input the user
    // unticks in the audio settings is not switched back on.
    juce::StringArray             knownDevices_;
    juce::String                  deviceStatus_;
    juce::MidiDeviceListConnection deviceListConnection_;

    // Lock-free synth MIDI queue (MIDI / message thread → audio thread).
    // Two producers (MIDI callback, on-screen keyboard) serialised by the lock;
    // the audio thread only reads and never takes it.
    juce::SpinLock                                  synthWriteLock_;
    static constexpr int kSynthQueueSize = 128;
    juce::AbstractFifo                              synthFifo_ { kSynthQueueSize };
    std::array<juce::MidiMessage, kSynthQueueSize>  synthMessages_;

    // CC2 breath [0..1] — written MIDI thread, read audio thread
    std::atomic<float> lastBreath_ { 0.f };

    // MIDI Learn: CC latency cache (written MIDI thread, read GUI timer)
    std::array<std::atomic<float>, 128> ccLatest_ {};
    mutable std::atomic<int>            lastCC_   { -1 };
};

} // namespace midi
