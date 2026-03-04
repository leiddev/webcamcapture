#include "webcam_interface.h"
#include "webcam_factory.h"

WebcamCapture::WebcamCapture(int deviceIndex, int width, int height) : impl(nullptr) {
    open(deviceIndex, width, height);
}

WebcamCapture::~WebcamCapture() {
    release();
}

bool WebcamCapture::open(int deviceIndex, int width, int height) {
    release();
    impl = WebcamFactory::create(deviceIndex, width, height);
    return impl != nullptr && impl->isOpened();
}

bool WebcamCapture::isOpened() const {
    return impl != nullptr && impl->isOpened();
}

void WebcamCapture::release() {
    if (impl) {
        impl->release();
        impl.reset();
    }
}

bool WebcamCapture::read(WebcamFrame& frame) {
    if (!impl || !impl->isOpened()) return false;
    return impl->read(frame);
}

WebcamFrame WebcamCapture::read() {
    WebcamFrame frame;
    read(frame);
    return frame;
}

bool WebcamCapture::grab() {
    if (!impl || !impl->isOpened()) return false;
    return impl->grab();
}

bool WebcamCapture::retrieve(WebcamFrame& frame) {
    if (!impl || !impl->isOpened()) return false;
    return impl->retrieve(frame);
}

bool WebcamCapture::startCapture() {
    if (!impl || !impl->isOpened()) return false;
    return impl->startCapture();
}

void WebcamCapture::stopCapture() {
    if (impl) {
        impl->stopCapture();
    }
}

double WebcamCapture::get(int propId) const {
    if (!impl) return 0;
    return impl->get(propId);
}

bool WebcamCapture::set(int propId, double value) {
    if (!impl) return false;
    return impl->set(propId, value);
}

bool WebcamCapture::setResolution(int width, int height) {
    if (!impl) return false;
    return impl->set(CAP_PROP_FRAME_WIDTH, width) && impl->set(CAP_PROP_FRAME_HEIGHT, height);
}

bool WebcamCapture::setFPS(int fps) {
    if (!impl) return false;
    return impl->set(CAP_PROP_FPS, fps);
}

void WebcamCapture::printInfo() const {
    if (impl) impl->printInfo();
}

int WebcamCapture::getDeviceCount() {
    return WebcamFactory::getDeviceCount();
}

bool WebcamCapture::getDeviceInfo(int index, std::string& name, std::string& path) {
    return WebcamFactory::getDeviceInfo(index, name, path);
}
