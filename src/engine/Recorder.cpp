#include "engine/Recorder.h"

namespace engine {

Recorder::Recorder() {
    // Power-of-two ring
    size_t pow2 = 1;
    while (pow2 < kRingSamples) pow2 <<= 1;
    ring_.assign(pow2, 0.f);
    ringMask_ = pow2 - 1;
}

Recorder::~Recorder() {
    stopRecording();
}

void Recorder::prepare(double sampleRate, int maxBlockSize) {
    sampleRate_ = sampleRate;
    maxBlockSize_ = maxBlockSize;
    // Keep ring as is (already large), just reset positions if not recording
    if (!isRecording()) {
        writePos_.store(0, std::memory_order_relaxed);
        readPos_.store(0, std::memory_order_relaxed);
    }
}

bool Recorder::startRecording(const juce::File& file) {
    if (isRecording()) return false;
    targetFile_ = file;
    // Ensure parent exists
    targetFile_.getParentDirectory().createDirectory();
    if (targetFile_.existsAsFile()) targetFile_.deleteFile();
    auto stream = targetFile_.createOutputStream();
    if (!stream) return false;
    juce::WavAudioFormat fmt;
    // Writer will be owned by writer thread; create here on message thread (ok)
    writer_.reset(fmt.createWriterFor(stream.get(), sampleRate_, 2, 24, {}, 0));
    if (!writer_) return false;
    stream.release(); // writer owns it
    // Reset ring
    writePos_.store(0, std::memory_order_relaxed);
    readPos_.store(0, std::memory_order_relaxed);
    writerRunning_.store(true, std::memory_order_release);
    recording_.store(true, std::memory_order_release);
    writerThread_ = std::thread([this]{ writerLoop(); });
    return true;
}

void Recorder::stopRecording() {
    if (!isRecording() && !writerRunning_.load()) return;
    recording_.store(false, std::memory_order_release);
    writerRunning_.store(false, std::memory_order_release);
    cv_.notify_all();
    if (writerThread_.joinable()) writerThread_.join();
    // writer_ destroyed here (on message thread after join)
    juce::ScopedLock sl(writerLock_);
    writer_.reset();
}

void Recorder::push(const float* left, const float* right, int numSamples) noexcept {
    if (!isRecording() || !left || !right || numSamples <= 0) return;
    // Check overflow: keep ~1 block headroom
    size_t w = writePos_.load(std::memory_order_relaxed);
    size_t r = readPos_.load(std::memory_order_acquire);
    size_t available = ring_.size() - (w - r);
    if (available < static_cast<size_t>(numSamples * 2 + 1024)) {
        // Drop: not enough space (should not happen with 10 s ring)
        return;
    }
    for (int i = 0; i < numSamples; ++i) {
        ring_[(w++) & ringMask_] = left[i];
        ring_[(w++) & ringMask_] = right[i];
    }
    writePos_.store(w, std::memory_order_release);
    cv_.notify_one();
}

void Recorder::writerLoop() {
    juce::AudioBuffer<float> buf(2, 512);
    while (writerRunning_.load(std::memory_order_acquire) || (readPos_.load(std::memory_order_acquire) != writePos_.load(std::memory_order_acquire))) {
        size_t r = readPos_.load(std::memory_order_acquire);
        size_t w = writePos_.load(std::memory_order_acquire);
        size_t availFrames = (w - r) / 2;
        if (availFrames == 0) {
            std::unique_lock<std::mutex> lk(mutex_);
            cv_.wait_for(lk, std::chrono::milliseconds(20), [this]{
                return !writerRunning_.load() || readPos_.load() != writePos_.load();
            });
            continue;
        }
        int toDo = static_cast<int>(std::min<size_t>(availFrames, 512));
        // Fill temp buffer from ring
        for (int i = 0; i < toDo; ++i) {
            float l = ring_[(r++) & ringMask_];
            float rr = ring_[(r++) & ringMask_];
            buf.setSample(0, i, l);
            buf.setSample(1, i, rr);
        }
        readPos_.store(r, std::memory_order_release);
        // Write (writer thread only)
        {
            juce::ScopedLock sl(writerLock_);
            if (writer_) writer_->writeFromAudioSampleBuffer(buf, 0, toDo);
        }
    }
}

} // namespace engine
