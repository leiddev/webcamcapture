#include "webcam_factory.h"
#include "webcam_interface.h"

#ifdef PLATFORM_WINDOWS
#include "vfw_capture.h"
#else
#include "v4l2_capture.h"
#endif

std::unique_ptr<WebcamCaptureImpl> WebcamFactory::create(int deviceIndex, int width, int height) {
#ifdef PLATFORM_WINDOWS
    return std::make_unique<VFWCapture>(deviceIndex, width, height);
#else
    return std::make_unique<V4L2Capture>(deviceIndex, width, height);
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
