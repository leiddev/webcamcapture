#ifndef AAC_FRAME_H
#define AAC_FRAME_H

#include <cstring>

// AACFrame: owned AAC bitstream container
// Owns encoded data buffer, with copy/move semantics
struct AACFrame {
    uint8_t* data;
    size_t size;
    int64_t pts;  // presentation timestamp in milliseconds

    AACFrame() : data(nullptr), size(0), pts(0) {}

    AACFrame(void* new_data, size_t size, int64_t pts)
        : data(nullptr), size(size), pts(pts) {
        if (size > 0 && new_data) {
            data = new uint8_t[size];
            memcpy(data, new_data, size);
        }
    }

    AACFrame(const AACFrame& other)
        : data(nullptr), size(0), pts(other.pts) {
        if (other.size > 0 && other.data) {
            data = new uint8_t[other.size];
            memcpy(data, other.data, other.size);
            size = other.size;
        }
    }

    AACFrame(AACFrame&& other) noexcept
        : data(other.data), size(other.size), pts(other.pts) {
        other.data = nullptr;
        other.size = 0;
    }

    AACFrame& operator=(const AACFrame& other) {
        if (this != &other) {
            delete[] data;
            data = nullptr;
            size = 0;
            pts = other.pts;
            if (other.size > 0 && other.data) {
                data = new uint8_t[other.size];
                memcpy(data, other.data, other.size);
                size = other.size;
            }
        }
        return *this;
    }

    AACFrame& operator=(AACFrame&& other) noexcept {
        if (this != &other) {
            delete[] data;
            data = other.data;
            size = other.size;
            pts = other.pts;
            other.data = nullptr;
            other.size = 0;
        }
        return *this;
    }

    ~AACFrame() {
        if (data) {
            delete[] data;
            data = nullptr;
        }
    }

    bool empty() const { return data == nullptr || size == 0; }
    void release() { if (data) { delete[] data; data = nullptr; } size = 0; }
};

#endif  // AAC_FRAME_H
