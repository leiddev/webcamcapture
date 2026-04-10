#include "audio_capture_factory.h"
#include "audio_capture_interface.h"

#ifdef __linux__
#include "alsa_capture.h"
#else
#include "wavein_capture.h"
#endif

std::unique_ptr<AudioCaptureImpl> AudioCaptureFactory::create(int deviceIndex) {
#ifdef __linux__
    return std::make_unique<ALSACapture>(deviceIndex);
#else
    return std::make_unique<WaveInCapture>(deviceIndex);
#endif
}

int AudioCaptureFactory::getDeviceCount() {
#ifdef __linux__
    return ALSACapture::getDeviceCount();
#else
    return WaveInCapture::getDeviceCount();
#endif
}

bool AudioCaptureFactory::getDeviceInfo(int index, std::string& name, std::string& path) {
#ifdef __linux__
    return ALSACapture::getDeviceInfo(index, name, path);
#else
    return WaveInCapture::getDeviceInfo(index, name, path);
#endif
}
