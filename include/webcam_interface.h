// Core webcam capture interfaces and data structures
// Defines WebcamFrame, enums (PixelFormat/Property/CaptureBackend),
// WebcamConfig, WebcamCaptureImpl (abstract), and WebcamCapture (facade)
#ifndef WEBCAM_CAPTURE_IMPL_H
#define WEBCAM_CAPTURE_IMPL_H

#include <string>
#include <cstdint>
#include <cstring>
#include <memory>

// WebcamFrame: RAII frame container with deep copy and move semantics
// Owns pixel data buffer (heap-allocated), copies on assignment/construction
struct WebcamFrame {
    uint8_t* data;
    int width;
    int height;
    int channels;
    size_t size;
    int64_t timestampUs;  // capture timestamp in microseconds
    bool isJpeg;

    WebcamFrame() : data(nullptr), width(0), height(0), channels(0), size(0), timestampUs(0), isJpeg(false) {}

    // Construct from raw buffer (allocates and copies data)
    WebcamFrame(void* new_data, size_t size, int width, int height, int channels, int64_t timestampUs, bool isJpeg)
        : data(nullptr), size(size), width(width), height(height), channels(channels), timestampUs(timestampUs), isJpeg(isJpeg) {
        data = new uint8_t[size];
        if (data) {
            memcpy(data, new_data, size);
        }
    }

    // Copy constructor - deep copy
    WebcamFrame(const WebcamFrame& other)
        : data(nullptr), size(0), width(other.width), height(other.height), channels(other.channels), timestampUs(other.timestampUs), isJpeg(other.isJpeg) {
        if (other.size > 0 && other.data != nullptr) {
            data = new uint8_t[other.size];
            memcpy(data, other.data, other.size);
            size = other.size;
        }
    }

    // Move constructor
    WebcamFrame(WebcamFrame&& other) noexcept
        : data(other.data), size(other.size), width(other.width), height(other.height), channels(other.channels), timestampUs(other.timestampUs), isJpeg(other.isJpeg){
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
            timestampUs = other.timestampUs;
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
            timestampUs = other.timestampUs;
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

    // empty: Check if frame is uninitialized or zero-sized
    bool empty() const { return data == nullptr || width == 0 || height == 0; }

    // release: Free buffer and reset all fields
    void release() { if (data) { delete[] data; data = nullptr; } width = height = 0; size = 0; isJpeg = false; }
};

// PixelFormat: Video codec / raw format fourcc identifiers
// Matches common V4L2 fourcc values (MJPG, YUYV, NV12, etc.)
enum class PixelFormat {
    MJPG,
    YUYV,
    NV12,
    NV21,
    H264,
    I420,
    UNKNOWN
};

// Property: Capture property IDs (mirrors OpenCV VideoCaptureProperties)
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

// CaptureBackend: Target capture API (platform-specific)
enum class CaptureBackend {
    AUTO,        // Auto-detect best available backend
    VFW,         // Windows VFW (Video for Windows)
    DIRECTSHOW   // Windows DirectShow
};

// WebcamConfig: User-facing configuration struct for capture device
// Passed to WebcamCapture / WebcamFactory::create to specify backend,
// device index, resolution, format, and framerate
struct WebcamConfig {
    CaptureBackend backend = CaptureBackend::VFW;
    int deviceIndex = 0;
    int width = 640;
    int height = 480;
    PixelFormat format = PixelFormat::MJPG;
    int fps = 30;

    // isValid: Sanity check that resolution and framerate are positive
    bool isValid() const {
        return width > 0 && height > 0 && fps > 0;
    }
};

// WebcamCaptureImpl: Abstract base class for all capture backends
// Defines the interface each platform-specific implementation (VFW,
// DirectShow, V4L2) must implement. Not directly constructed by users;
// use WebcamCapture or WebcamFactory instead.
class WebcamCaptureImpl {
public:
    explicit WebcamCaptureImpl(const WebcamConfig& config = WebcamConfig())
        : deviceIndex(config.deviceIndex), width(config.width), height(config.height),
          fps(config.fps), pixelFormat(config.format) {}
    virtual ~WebcamCaptureImpl() {}

    // open: Initialize capture device and start streaming
    virtual bool open() = 0;

    // isOpened: Check whether device is currently open
    virtual bool isOpened() const = 0;

    // release: Stop capture and free all resources
    virtual void release() = 0;

    // read: Blocking single-frame read with timeout
    virtual bool read(WebcamFrame& frame) = 0;

    // grab: Trigger frame acquisition (used in open-read-retrieve pattern)
    virtual bool grab() = 0;

    // retrieve: Pop the latest grabbed frame from the queue
    virtual bool retrieve(WebcamFrame& frame) = 0;

    // startCapture: Begin continuous capture mode
    virtual bool startCapture() { return true; }

    // stopCapture: Halt continuous capture mode
    virtual void stopCapture() {}

    // get: Read a capture property (resolution, fps, format, brightness, etc.)
    virtual double get(int propId) const = 0;

    // set: Write a capture property
    virtual bool set(int propId, double value) = 0;

    // printInfo: Log device info and current settings to stdout
    virtual void printInfo() const {}

    // getDeviceCount: Return number of available capture devices (static)
    static int getDeviceCount() { return 0; }

    // getDeviceInfo: Query name/path for a device by index (static)
    static bool getDeviceInfo(int index, std::string& name, std::string& path) { return false; }

protected:
    int deviceIndex;
    int width;
    int height;
    int fps;
    PixelFormat pixelFormat;
};

// WebcamCapture: Public facade wrapping a platform-specific WebcamCaptureImpl
// Delegates all operations to the underlying backend (VFW/DirectShow/V4L2).
// Provides a clean, backend-agnostic API for callers.
class WebcamCapture {
public:
    // Construct with optional config; backend is selected from config.backend
    explicit WebcamCapture(const WebcamConfig& config = WebcamConfig());
    ~WebcamCapture();

    // open: Initialize capture with given config (or previously set config)
    bool open(const WebcamConfig& config);

    // isOpened: Returns true if capture device is currently open
    bool isOpened() const;

    // release: Stop capture and free all resources
    void release();

    // read: Blocking single-frame read (calls grab + retrieve internally)
    bool read(WebcamFrame& frame);
    WebcamFrame read();

    // grab: Trigger frame acquisition (open-read-retrieve pattern)
    bool grab();

    // retrieve: Pop the latest grabbed frame
    bool retrieve(WebcamFrame& frame);

    // startCapture: Begin continuous capture mode
    bool startCapture();

    // stopCapture: Halt continuous capture mode
    void stopCapture();

    // get: Read a capture property
    double get(int propId) const;

    // set: Write a capture property
    bool set(int propId, double value);

    // setResolution: Convenience setter for width + height
    bool setResolution(int width, int height);

    // setFPS: Convenience setter for framerate
    bool setFPS(int fps);

    // printInfo: Log device info to stdout
    void printInfo() const;

    // getDeviceCount: Return number of available devices for given backend
    static int getDeviceCount(CaptureBackend backend);

    // getDeviceInfo: Query name/path for a device by index
    static bool getDeviceInfo(CaptureBackend backend, int index, std::string& name, std::string& path);

private:
    std::unique_ptr<WebcamCaptureImpl> impl;
};

#endif // WEBCAM_CAPTURE_IMPL_H
