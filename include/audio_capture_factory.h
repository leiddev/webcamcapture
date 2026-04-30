// Factory for creating platform-specific audio capture implementations
// Abstracts backend selection (ALSA/WaveIn) from caller
#ifndef AUDIO_CAPTURE_FACTORY_H
#define AUDIO_CAPTURE_FACTORY_H

#include <memory>
#include <string>
#include "audio_capture_interface.h"

class AudioCaptureImpl;

class AudioCaptureFactory {
public:
    // create: Instantiate a capture backend for the given device
    // Selects ALSA (Linux) or WaveIn (Windows) based on platform
    static std::unique_ptr<AudioCaptureImpl> create(const AudioCaptureConfig& config);

    // getDeviceCount: Return number of available capture devices for current platform
    static int getDeviceCount();

    // getDeviceInfo: Populate name and path for device at index
    static bool getDeviceInfo(int index, std::string& name, std::string& path);
};

#endif // AUDIO_CAPTURE_FACTORY_H
