#include "webcam_factory.h"
#include "webcam_interface.h"
#include "test_pattern_capture.h"

#ifdef _WIN32
#include "vfw_capture.h"
#include "directshow_capture.h"
#else
#include "v4l2_capture.h"
#endif

std::unique_ptr<WebcamCaptureImpl> WebcamFactory::create(const WebcamConfig& config) {
    if (config.backend == CaptureBackend::TEST_PATTERN) {
        return std::make_unique<TestPatternCapture>(config);
    }
#ifdef _WIN32
    if (config.backend == CaptureBackend::DIRECTSHOW) {
        return std::make_unique<DirectShowCapture>(config);
    }
    else {
        return std::make_unique<VFWCapture>(config);
    }
#else
    return std::make_unique<V4L2Capture>(config);
#endif
}

int WebcamFactory::getDeviceCount(CaptureBackend backend) {
    if (backend == CaptureBackend::TEST_PATTERN) {
        return TestPatternCapture::getDeviceCount();
    }
#ifdef _WIN32
  if (backend == CaptureBackend::DIRECTSHOW) {
      return DirectShowCapture::getDeviceCount();
  }
  else {
      return VFWCapture::getDeviceCount();
  }
#else
    return V4L2Capture::getDeviceCount();
#endif
}

bool WebcamFactory::getDeviceInfo(CaptureBackend backend, int index, std::string& name, std::string& path) {
    if (backend == CaptureBackend::TEST_PATTERN) {
        return TestPatternCapture::getDeviceInfo(index, name, path);
    }
#ifdef _WIN32
    if (backend == CaptureBackend::DIRECTSHOW) {
        return DirectShowCapture::getDeviceInfo(index, name, path);
    }
    else {
        return VFWCapture::getDeviceInfo(index, name, path);
    }
#else
    return V4L2Capture::getDeviceInfo(index, name, path);
#endif
}
