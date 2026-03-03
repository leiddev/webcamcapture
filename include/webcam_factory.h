#ifndef WEBCAM_FACTORY_H
#define WEBCAM_FACTORY_H

#include <memory>
#include <string>

class WebcamCaptureImpl;

class WebcamFactory {
public:
    static std::unique_ptr<WebcamCaptureImpl> create(int deviceIndex, int width = 640, int height = 480);
    static int getDeviceCount();
    static bool getDeviceInfo(int index, std::string& name, std::string& path);
};

#endif // WEBCAM_FACTORY_H
