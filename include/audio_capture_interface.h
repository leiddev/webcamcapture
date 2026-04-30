// Cross-platform audio capture interfaces
// Defines AudioCaptureImpl (abstract), and AudioCapture (facade)
// AudioCapture facade is implemented in audio_capture_interface.cpp
#ifndef AUDIO_CAPTURE_H
#define AUDIO_CAPTURE_H

#include <string>
#include <cstdint>
#include <cstring>
#include <memory>

#include "audio_frame.h"

// AudioCaptureBackend: Target capture API (platform-specific)
enum class AudioCaptureBackend {
    AUTO,         // Auto-detect best available backend
    TEST_WAVE     // Virtual test wave generator (single tone signal)
};

// AudioCaptureConfig: User-facing configuration struct for capture device
// Passed to AudioCapture / AudioCaptureFactory::create to specify backend,
// device index, resolution, format, and framerate
struct AudioCaptureConfig {
    AudioCaptureBackend backend = AudioCaptureBackend::AUTO;
    int deviceIndex = -1;  // -1 for auto
    int sampleRate = 16000;
    int channels = 1;      // 1=mono, 2=stereo
    int frameSize = 1024;  // 1024 samples to be read per channel every time

    // isValid: Sanity check that resolution and framerate are positive
    bool isValid() const {
        return (sampleRate >= 8000) && (channels > 0) && (channels < 3) && (frameSize > 512);
    }
};

// AudioCaptureImpl: abstract base class for all capture backends
class AudioCaptureImpl {
public:
    explicit AudioCaptureImpl(const AudioCaptureConfig& config = AudioCaptureConfig())
        : deviceIndex_(config.deviceIndex) {}
    virtual ~AudioCaptureImpl() {}

    virtual bool open(int deviceIndex = -1) = 0;
    virtual void close() = 0;
    virtual bool read(AudioFrame& frame) = 0;
    virtual bool isOpened() const = 0;
    virtual bool checkDeviceStatus() { return true; }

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
    explicit AudioCapture(const AudioCaptureConfig& config = AudioCaptureConfig());
    ~AudioCapture();

    bool open(int deviceIndex = -1);
    void close();
    bool read(AudioFrame& frame);
    bool isOpened() const;
    bool checkDeviceStatus();

    static int getDeviceCount();
    static bool getDeviceInfo(int index, std::string& name, std::string& path);

private:
    std::unique_ptr<AudioCaptureImpl> impl_;
};

#endif  // AUDIO_CAPTURE_H
