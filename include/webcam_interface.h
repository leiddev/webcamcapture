#ifndef WEBCAM_CAPTURE_IMPL_H
#define WEBCAM_CAPTURE_IMPL_H

#include <string>
#include <cstdint>
#include <cstring>
#include <memory>

struct WebcamFrame {
    uint8_t* data;
    int width;
    int height;
    int channels;
    size_t size;
    bool isJpeg;

    WebcamFrame() : data(nullptr), width(0), height(0), channels(0), size(0), isJpeg(false) {}

    WebcamFrame(void* new_data, size_t size, int width, int height, int channels, bool isJpeg)
        : data(nullptr), size(size), width(width), height(height), channels(channels), isJpeg(isJpeg) {
        data = new uint8_t[size];
        if (data) {
            memcpy(data, new_data, size);
        }
    }

    // Copy constructor - deep copy
    WebcamFrame(const WebcamFrame& other)
        : data(nullptr), size(0), width(other.width), height(other.height), channels(other.channels), isJpeg(other.isJpeg) {
        if (other.size > 0 && other.data != nullptr) {
            data = new uint8_t[other.size];
            memcpy(data, other.data, other.size);
            size = other.size;
        }
    }

    // Move constructor
    WebcamFrame(WebcamFrame&& other) noexcept
        : data(other.data), size(other.size), width(other.width), height(other.height), channels(other.channels), isJpeg(other.isJpeg){
        other.data = nullptr;
        other.size = 0;
    }

    // Copy assignment operator
    WebcamFrame& operator=(const WebcamFrame& other) {
        if (this != &other) {
            delete[] data;
            data = nullptr;
            size = 0;
            width = other.width;
            height = other.height;
            channels = other.channels;
            isJpeg = other.isJpeg;
            if (other.size > 0 && other.data != nullptr) {
                data = new uint8_t[other.size];
                memcpy(data, other.data, other.size);
                size = other.size;
            }
        }
        return *this;
    }

    // Move assignment operator
    WebcamFrame& operator=(WebcamFrame&& other) noexcept {
        if (this != &other) {
            delete[] data;
            data = other.data;
            size = other.size;
            width = other.width;
            height = other.height;
            channels = other.channels;
            isJpeg = other.isJpeg;
            other.data = nullptr;
            other.size = 0;
        }
        return *this;
    }

    // Destructor - frees memory
    ~WebcamFrame() {
        if (data) {
            delete[] data;
            data = nullptr;
        }
    }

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

enum class CaptureBackend {
    AUTO,
    VFW,
    DIRECTSHOW
};

struct WebcamConfig {
    CaptureBackend backend = CaptureBackend::VFW;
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

    static int getDeviceCount(CaptureBackend backend);
    static bool getDeviceInfo(CaptureBackend backend, int index, std::string& name, std::string& path);

private:
    std::unique_ptr<WebcamCaptureImpl> impl;
};

#endif // WEBCAM_CAPTURE_IMPL_H
