#ifndef WEBCAM_FACTORY_H
#define WEBCAM_FACTORY_H

#include <memory>
#include <string>
#include "webcam_interface.h"

class WebcamCaptureImpl;

class WebcamFactory {
public:
    static std::unique_ptr<WebcamCaptureImpl> create(const WebcamConfig& config);
    static int getDeviceCount(CaptureBackend backend);
    static bool getDeviceInfo(CaptureBackend backend, int index, std::string& name, std::string& path);
};

#endif // WEBCAM_FACTORY_H
