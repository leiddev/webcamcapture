#include "audio_capture_factory.h"
#include "audio_capture_interface.h"

#ifdef __linux__
#include "alsa_capture.h"
#else
#include "wavein_capture.h"
#endif
#include "test_wave_capture.h"

std::unique_ptr<AudioCaptureImpl> AudioCaptureFactory::create(const AudioCaptureConfig& config) {
    if (config.backend == AudioCaptureBackend::TEST_WAVE) {
        return std::make_unique<TestWaveCapture>(config);
    }
#ifdef __linux__
    return std::make_unique<ALSACapture>(config);
#else
    return std::make_unique<WaveInCapture>(config);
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
