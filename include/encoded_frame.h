#ifndef ENCODER_FRAME_H
#define ENCODER_FRAME_H

#include <cstring>

// EncodedFrame: owned encoded bitstream container
// Owns encoded data buffer, with copy/move semantics
struct EncodedFrame {
    uint8_t* data;
    size_t size;
    bool keyframe;
    int64_t pts;  // presentation timestamp in milliseconds
    int64_t dts;

    EncodedFrame() : data(nullptr), size(0), keyframe(false), pts(0), dts(0) {}

    EncodedFrame(void* new_data, size_t size, bool keyframe, int64_t pts, int64_t dts = 0)
        : data(nullptr), size(size), keyframe(keyframe), pts(pts), dts(dts) {
        if (size > 0 && new_data) {
            data = new uint8_t[size];
            memcpy(data, new_data, size);
        }
    }

    EncodedFrame(const EncodedFrame& other)
        : data(nullptr), size(0), keyframe(other.keyframe), pts(other.pts), dts(other.dts) {
        if (other.size > 0 && other.data) {
            data = new uint8_t[other.size];
            memcpy(data, other.data, other.size);
            size = other.size;
        }
    }

    EncodedFrame(EncodedFrame&& other) noexcept
        : data(other.data), size(other.size), keyframe(other.keyframe),
        pts(other.pts), dts(other.dts) {
        other.data = nullptr;
        other.size = 0;
    }

    EncodedFrame& operator=(const EncodedFrame& other) {
        if (this != &other) {
            delete[] data;
            data = nullptr;
            size = 0;
            keyframe = other.keyframe;
            pts = other.pts;
            dts = other.dts;
            if (other.size > 0 && other.data) {
                data = new uint8_t[other.size];
                memcpy(data, other.data, other.size);
                size = other.size;
            }
        }
        return *this;
    }

    EncodedFrame& operator=(EncodedFrame&& other) noexcept {
        if (this != &other) {
            delete[] data;
            data = other.data;
            size = other.size;
            keyframe = other.keyframe;
            pts = other.pts;
            dts = other.dts;
            other.data = nullptr;
            other.size = 0;
        }
        return *this;
    }

    ~EncodedFrame() {
        if (data) {
            delete[] data;
            data = nullptr;
        }
    }

    bool empty() const { return data == nullptr || size == 0; }

    void release() {
        if (data) {
            delete[] data;
            data = nullptr;
        }
        size = 0;
    }
};

#endif // ENCODER_FRAME_H
