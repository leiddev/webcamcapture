#ifndef WEBCAM_FRAME_H
#define WEBCAM_FRAME_H

#include <cstring>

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

#endif // WEBCAM_FRAME_H
