#include "audio_capture_interface.h"
#include "audio_capture_factory.h"

AudioCapture::AudioCapture(const AudioCaptureConfig& config) : impl_(AudioCaptureFactory::create(config)) {}

AudioCapture::~AudioCapture() {
    if (impl_) {
        impl_->close();
    }
}

bool AudioCapture::open(int deviceIndex) {
    if (!impl_) return false;
    return impl_->open(deviceIndex);
}

void AudioCapture::close() {
    if (impl_) impl_->close();
}

bool AudioCapture::read(AudioFrame& frame) {
    if (!impl_) return false;
    return impl_->read(frame);
}

bool AudioCapture::isOpened() const {
    return impl_ && impl_->isOpened();
}

bool AudioCapture::checkDeviceStatus() {
    if (!impl_) return false;
    return impl_->checkDeviceStatus();
}

int AudioCapture::getDeviceCount() {
    return AudioCaptureFactory::getDeviceCount();
}

bool AudioCapture::getDeviceInfo(int index, std::string& name, std::string& path) {
    return AudioCaptureFactory::getDeviceInfo(index, name, path);
}
