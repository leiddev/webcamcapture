// Cross-platform audio capture interfaces and data structures
// Defines AudioFrame, AudioCaptureImpl (abstract), and AudioCapture (facade)
// AudioCapture facade is implemented in audio_capture_interface.cpp
#ifndef AUDIO_CAPTURE_H
#define AUDIO_CAPTURE_H

#include <string>
#include <cstdint>
#include <cstring>
#include <memory>

// AudioFrame: RAII PCM audio container with deep copy and move semantics
// Owns PCM data buffer (heap-allocated), copies on assignment/construction
struct AudioFrame {
    int16_t* data;
    int samples;       // number of samples per channel
    int channels;     // 1=mono, 2=stereo
    int sampleRate;    // Hz (44100, 48000, etc.)
    int64_t timestampUs;  // capture timestamp in microseconds

    AudioFrame() : data(nullptr), samples(0), channels(0), sampleRate(0), timestampUs(0) {}

    AudioFrame(int16_t* new_data, int samples, int channels, int sampleRate, int64_t timestampUs)
        : data(nullptr), samples(samples), channels(channels),
          sampleRate(sampleRate), timestampUs(timestampUs) {
        size_t totalSamples = static_cast<size_t>(samples) * channels;
        if (totalSamples > 0 && new_data) {
            data = new int16_t[totalSamples];
            memcpy(data, new_data, totalSamples * sizeof(int16_t));
        }
    }

    AudioFrame(const AudioFrame& other)
        : data(nullptr), samples(other.samples), channels(other.channels),
          sampleRate(other.sampleRate), timestampUs(other.timestampUs) {
        size_t totalSamples = static_cast<size_t>(other.samples) * other.channels;
        if (totalSamples > 0 && other.data) {
            data = new int16_t[totalSamples];
            memcpy(data, other.data, totalSamples * sizeof(int16_t));
        }
    }

    AudioFrame(AudioFrame&& other) noexcept
        : data(other.data), samples(other.samples), channels(other.channels),
          sampleRate(other.sampleRate), timestampUs(other.timestampUs) {
        other.data = nullptr;
        other.samples = 0;
    }

    AudioFrame& operator=(const AudioFrame& other) {
        if (this != &other) {
            delete[] data;
            data = nullptr;
            samples = other.samples;
            channels = other.channels;
            sampleRate = other.sampleRate;
            timestampUs = other.timestampUs;
            size_t totalSamples = static_cast<size_t>(other.samples) * other.channels;
            if (totalSamples > 0 && other.data) {
                data = new int16_t[totalSamples];
                memcpy(data, other.data, totalSamples * sizeof(int16_t));
            }
        }
        return *this;
    }

    AudioFrame& operator=(AudioFrame&& other) noexcept {
        if (this != &other) {
            delete[] data;
            data = other.data;
            samples = other.samples;
            channels = other.channels;
            sampleRate = other.sampleRate;
            timestampUs = other.timestampUs;
            other.data = nullptr;
            other.samples = 0;
        }
        return *this;
    }

    ~AudioFrame() {
        if (data) {
            delete[] data;
            data = nullptr;
        }
    }

    bool empty() const { return data == nullptr || samples == 0; }
    void release() { if (data) { delete[] data; data = nullptr; } samples = 0; channels = 0; sampleRate = 0; timestampUs = 0; }
};

// AudioCaptureImpl: abstract base class for all capture backends
class AudioCaptureImpl {
public:
    explicit AudioCaptureImpl(int deviceIndex = 0) : deviceIndex_(deviceIndex) {}
    virtual ~AudioCaptureImpl() {}

    virtual bool open(int deviceIndex = 0) = 0;
    virtual void close() = 0;
    virtual bool read(AudioFrame& frame) = 0;
    virtual bool isOpened() const = 0;

    virtual bool setSampleRate(int sampleRate) { (void)sampleRate; return false; }
    virtual bool setChannels(int channels) { (void)channels; return false; }

    static int getDeviceCount();
    static bool getDeviceInfo(int index, std::string& name, std::string& path);

protected:
    int deviceIndex_;
};

// AudioCapture: public facade wrapping a platform-specific AudioCaptureImpl
// Delegates all operations to the underlying backend (ALSA/WaveIn).
// Provides a clean, backend-agnostic API for callers.
// Implementation is in audio_capture_interface.cpp
class AudioCapture {
public:
    explicit AudioCapture(int deviceIndex = 0);
    ~AudioCapture();

    bool open(int deviceIndex = 0);
    void close();
    bool read(AudioFrame& frame);
    bool isOpened() const;

    bool setSampleRate(int sampleRate);
    bool setChannels(int channels);

    static int getDeviceCount();
    static bool getDeviceInfo(int index, std::string& name, std::string& path);

private:
    std::unique_ptr<AudioCaptureImpl> impl_;
};

#endif  // AUDIO_CAPTURE_H
