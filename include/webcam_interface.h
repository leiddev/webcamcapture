#ifndef WEBCAM_CAPTURE_IMPL_H
#define WEBCAM_CAPTURE_IMPL_H

#include <string>
#include <cstdint>
#include <memory>

struct WebcamFrame {
    uint8_t* data;
    int width;
    int height;
    int channels;
    size_t size;
    bool isJpeg;

    WebcamFrame() : data(nullptr), width(0), height(0), channels(3), size(0), isJpeg(false) {}
    WebcamFrame(uint8_t* img_data, int w, int h, int ch)
        : data(img_data), width(w), height(h), channels(ch), size(static_cast<size_t>(w) * h * ch), isJpeg(false) {}

    bool empty() const { return data == nullptr || width == 0 || height == 0; }
    void release() { if (data) { delete[] data; data = nullptr; } width = height = 0; size = 0; isJpeg = false; }
};

enum class PixelFormat {
    MJPG,
    YUYV,
    NV12,
    NV21,
    H264,
    I420,
    UNKNOWN
};

enum Property {
    CAP_PROP_FRAME_WIDTH = 0,
    CAP_PROP_FRAME_HEIGHT = 1,
    CAP_PROP_FPS = 2,
    CAP_PROP_FORMAT = 3,
    CAP_PROP_MODE = 4,
    CAP_PROP_BRIGHTNESS = 5,
    CAP_PROP_CONTRAST = 6,
    CAP_PROP_SATURATION = 7,
    CAP_PROP_HUE = 9,
    CAP_PROP_GAIN = 10,
    CAP_PROP_EXPOSURE = 11
};

struct WebcamConfig {
    int deviceIndex = 0;
    int width = 640;
    int height = 480;
    PixelFormat format = PixelFormat::MJPG;
    int fps = 30;

    bool isValid() const {
        return width > 0 && height > 0 && fps > 0;
    }
};

class WebcamCaptureImpl {
public:
    explicit WebcamCaptureImpl(const WebcamConfig& config = WebcamConfig())
        : deviceIndex(config.deviceIndex), width(config.width), height(config.height),
          fps(config.fps), pixelFormat(config.format) {}
    virtual ~WebcamCaptureImpl() {}

    virtual bool open() = 0;
    virtual bool isOpened() const = 0;
    virtual void release() = 0;

    virtual bool read(WebcamFrame& frame) = 0;
    virtual bool grab() = 0;
    virtual bool retrieve(WebcamFrame& frame) = 0;

    virtual bool startCapture() { return true; }
    virtual void stopCapture() {}

    virtual double get(int propId) const = 0;
    virtual bool set(int propId, double value) = 0;

    virtual void printInfo() const {}

    static int getDeviceCount() { return 0; }
    static bool getDeviceInfo(int index, std::string& name, std::string& path) { return false; }

protected:
    int deviceIndex;
    int width;
    int height;
    int fps;
    PixelFormat pixelFormat;
};

class WebcamCapture {
public:
    explicit WebcamCapture(const WebcamConfig& config = WebcamConfig());
    ~WebcamCapture();

    bool open(const WebcamConfig& config);
    bool isOpened() const;
    void release();

    bool read(WebcamFrame& frame);
    WebcamFrame read();

    bool grab();
    bool retrieve(WebcamFrame& frame);

    bool startCapture();
    void stopCapture();

    double get(int propId) const;
    bool set(int propId, double value);

    bool setResolution(int width, int height);
    bool setFPS(int fps);

    void printInfo() const;

    static int getDeviceCount();
    static bool getDeviceInfo(int index, std::string& name, std::string& path);

private:
    std::unique_ptr<WebcamCaptureImpl> impl;
};

#endif // WEBCAM_CAPTURE_IMPL_H
