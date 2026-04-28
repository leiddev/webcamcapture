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

// AudioCaptureImpl: abstract base class for all capture backends
class AudioCaptureImpl {
public:
    explicit AudioCaptureImpl(int deviceIndex = -1) : deviceIndex_(deviceIndex) {}
    virtual ~AudioCaptureImpl() {}

    virtual bool open(int deviceIndex = -1) = 0;
    virtual void close() = 0;
    virtual bool read(AudioFrame& frame) = 0;
    virtual bool isOpened() const = 0;

    virtual bool setSampleRate(int sampleRate) { (void)sampleRate; return false; }
    virtual bool setChannels(int channels) { (void)channels; return false; }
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
    explicit AudioCapture(int deviceIndex = -1);
    ~AudioCapture();

    bool open(int deviceIndex = -1);
    void close();
    bool read(AudioFrame& frame);
    bool isOpened() const;

    bool setSampleRate(int sampleRate);
    bool setChannels(int channels);

    bool checkDeviceStatus();

    static int getDeviceCount();
    static bool getDeviceInfo(int index, std::string& name, std::string& path);

private:
    std::unique_ptr<AudioCaptureImpl> impl_;
};

#endif  // AUDIO_CAPTURE_H
