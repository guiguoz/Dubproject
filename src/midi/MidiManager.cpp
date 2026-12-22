#include "MidiManager.h"

#include <utility>

namespace midi {

MidiManager::MidiManager(std::function<void(int slot, bool noteOn)> onSamplerNote) noexcept
    : onSamplerNote_(std::move(onSamplerNote))
{
}

MidiManager::~MidiManager()
{
    stop();
}

void MidiManager::start(juce::AudioDeviceManager& deviceManager)
{
    deviceManager_ = &deviceManager;

    // Empty identifier = every enabled input, including ones enabled later.
    deviceManager_->addMidiInputDeviceCallback({}, this);
    enableNewDevices();
    deviceListConnection_ = juce::MidiDeviceListConnection::make([this] { enableNewDevices(); });
}

void MidiManager::enableNewDevices()
{
    if (deviceManager_ == nullptr) return;

    juce::StringArray present, opened, refused;
    for (const auto& device : juce::MidiInput::getAvailableDevices())
    {
        if (!knownDevices_.contains(device.identifier))
        {
            deviceManager_->setMidiInputDeviceEnabled(device.identifier, true);
            if (!deviceManager_->isMidiInputDeviceEnabled(device.identifier))
            {
                refused.add(device.name);   // pas "connu" : on réessaiera au prochain changement
                continue;
            }
        }
        present.add(device.identifier);
        opened.add(device.name);
    }
    knownDevices_ = present;

    if (!opened.isEmpty())
        deviceStatus_ = "MIDI : " + opened.joinIntoString(", ");
    else if (!refused.isEmpty())
        deviceStatus_ = juce::String::fromUTF8("MIDI occup\xc3\xa9 par une autre application : ")
                      + refused.joinIntoString(", ");
    else
        deviceStatus_ = juce::String::fromUTF8("Aucun clavier MIDI d\xc3\xa9tect\xc3\xa9");

    juce::Logger::writeToLog("[MIDI] opened=[" + opened.joinIntoString(", ")
                             + "]  refused=[" + refused.joinIntoString(", ") + "]");
}

void MidiManager::stop()
{
    deviceListConnection_.reset();
    if (deviceManager_ == nullptr) return;

    deviceManager_->removeMidiInputDeviceCallback({}, this);
    deviceManager_ = nullptr;
}

void MidiManager::setNoteMapping(int midiNote, int slotIndex) noexcept
{
    mapper_.setMapping(midiNote, slotIndex);
}

int MidiManager::getSlotForNote(int midiNote) const noexcept
{
    return mapper_.getSlot(midiNote);
}

void MidiManager::clearMappings() noexcept
{
    mapper_.clearMappings();
}

void MidiManager::setEwiDeviceName(const juce::String& name) noexcept
{
    const juce::SpinLock::ScopedLockType lock(ewiDeviceNameLock_);
    ewiDeviceName_ = name;
}

bool MidiManager::isEwiDevice(const juce::String& deviceName) const noexcept
{
    const juce::SpinLock::ScopedLockType lock(ewiDeviceNameLock_);
    return deviceName.containsIgnoreCase(ewiDeviceName_);
}

void MidiManager::consumeSynthMidi(juce::MidiBuffer& dest, int numSamples) noexcept
{
    const int numReady = synthFifo_.getNumReady();
    if (numReady <= 0) return;

    int start1, size1, start2, size2;
    synthFifo_.prepareToRead(numReady, start1, size1, start2, size2);

    for (int i = 0; i < size1; ++i)
        dest.addEvent(synthMessages_[static_cast<std::size_t>(start1 + i)], 0);
    for (int i = 0; i < size2; ++i)
        dest.addEvent(synthMessages_[static_cast<std::size_t>(start2 + i)], 0);

    synthFifo_.finishedRead(size1 + size2);
    juce::ignoreUnused(numSamples);
}

void MidiManager::handleIncomingMidiMessage(juce::MidiInput* source,
                                             const juce::MidiMessage& message)
{
    // This runs on the MIDI system thread — NO allocation, no lock held for long.

    // Cache all CC values globally for MIDI learn (any device)
    if (message.isController())
    {
        const int cc = message.getControllerNumber();
        ccLatest_[static_cast<std::size_t>(cc)].store(
            message.getControllerValue() / 127.f, std::memory_order_relaxed);
        lastCC_.store(cc, std::memory_order_relaxed);
    }

    const juce::String deviceName = (source != nullptr) ? source->getName() : juce::String{};
    const bool fromEwi = isEwiDevice(deviceName);

    if (fromEwi)
    {
        // CC2 breath — also cache as atomic for ducking
        if (message.isController() && message.getControllerNumber() == 2)
            lastBreath_.store(message.getControllerValue() / 127.f,
                              std::memory_order_relaxed);

        pushToSynth(message);
        // EWI notes are NOT routed to the sampler
        return;
    }

    // Other devices: a note mapped to a slot triggers the sampler, any other note
    // plays the synth.
    if (message.isNoteOnOrOff())
    {
        const int slot = mapper_.getSlot(message.getNoteNumber());
        if (slot < 0)
            pushToSynth(message);
        else if (onSamplerNote_)
            onSamplerNote_(slot, message.isNoteOn());
    }
    else if (message.isPitchWheel() || message.isChannelPressure() || message.isAftertouch()
             || message.isControllerOfType(1))
    {
        // Other CCs stay out of the synth: they drive MIDI learn and panic.
        pushToSynth(message);
    }
}

void MidiManager::pushToSynth(const juce::MidiMessage& message) noexcept
{
    const juce::SpinLock::ScopedLockType lock(synthWriteLock_);
    int start1, size1, start2, size2;
    synthFifo_.prepareToWrite(1, start1, size1, start2, size2);
    if (size1 > 0)
        synthMessages_[static_cast<std::size_t>(start1)] = message;
    else if (size2 > 0)
        synthMessages_[static_cast<std::size_t>(start2)] = message;
    synthFifo_.finishedWrite(size1 + size2);
}

} // namespace midi
