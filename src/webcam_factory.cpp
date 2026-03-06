#include "webcam_factory.h"
#include "webcam_interface.h"

#ifdef PLATFORM_WINDOWS
#include "vfw_capture.h"
#else
#include "v4l2_capture.h"
#endif

std::unique_ptr<WebcamCaptureImpl> WebcamFactory::create(const WebcamConfig& config) {
#ifdef PLATFORM_WINDOWS
    return std::make_unique<VFWCapture>(config.deviceIndex, config.width, config.height, config.format);
#else
    return std::make_unique<V4L2Capture>(config.deviceIndex, config.width, config.height, config.format);
#endif
}

int WebcamFactory::getDeviceCount() {
#ifdef PLATFORM_WINDOWS
    return VFWCapture::getDeviceCount();
#else
    return V4L2Capture::getDeviceCount();
#endif
}

bool WebcamFactory::getDeviceInfo(int index, std::string& name, std::string& path) {
#ifdef PLATFORM_WINDOWS
    return VFWCapture::getDeviceInfo(index, name, path);
#else
    return V4L2Capture::getDeviceInfo(index, name, path);
#endif
}
