#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <vector>

namespace engine {

// Lock-free SPSC ring for stereo interleaved float, writer thread writes WAV.
// No alloc in push() (audio thread).
class Recorder {
public:
    Recorder();
    ~Recorder();

    void prepare(double sampleRate, int maxBlockSize);
    bool startRecording(const juce::File& file);
    void stopRecording();
    bool isRecording() const noexcept { return recording_.load(std::memory_order_acquire); }

    // Audio thread: push interleaved stereo (left/right, numSamples)
    void push(const float* left, const float* right, int numSamples) noexcept;

    double getSampleRate() const noexcept { return sampleRate_; }

private:
    void writerLoop();

    double sampleRate_ = 48000.0;
    int maxBlockSize_ = 512;

    // Ring buffer: power-of-two, single writer (audio) / single reader (writer thread)
    static constexpr size_t kRingFrames = 48000 * 10; // 10 s stereo
    static constexpr size_t kRingSamples = kRingFrames * 2;
    std::vector<float> ring_;
    size_t ringMask_ = 0;
    std::atomic<size_t> writePos_{0};
    std::atomic<size_t> readPos_{0};

    std::atomic<bool> recording_{false};
    std::atomic<bool> writerRunning_{false};
    std::thread writerThread_;
    std::mutex mutex_;
    std::condition_variable cv_;
    juce::File targetFile_;
    std::unique_ptr<juce::AudioFormatWriter> writer_;
    juce::CriticalSection writerLock_; // only writer thread touches writer_
};

} // namespace engine
