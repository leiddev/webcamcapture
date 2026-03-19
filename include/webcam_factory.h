// Factory for creating platform-specific webcam capture implementations
// Abstracts backend selection (VFW/DirectShow) from caller
#ifndef WEBCAM_FACTORY_H
#define WEBCAM_FACTORY_H

#include <memory>
#include <string>
#include "webcam_interface.h"

class WebcamCaptureImpl;

class WebcamFactory {
public:
    // create: Instantiate a capture backend matching the config
    // Selects VFW/DirectShow/V4L2 based on config.backend
    static std::unique_ptr<WebcamCaptureImpl> create(const WebcamConfig& config);

    // getDeviceCount: Return number of available devices for given backend
    static int getDeviceCount(CaptureBackend backend);

    // getDeviceInfo: Populate name and path for device at index
    static bool getDeviceInfo(CaptureBackend backend, int index, std::string& name, std::string& path);
};

#endif // WEBCAM_FACTORY_H
