// AAC encoder interface
// Defines AACFrame and AACEncoder abstract base class
#ifndef AAC_ENCODER_H
#define AAC_ENCODER_H

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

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

// AACEncoder: abstract encoder base
class AACEncoder {
public:
    virtual ~AACEncoder() {}

    virtual bool init(int sampleRate, int channels, int bitrate = 128000) = 0;
    virtual void close() = 0;
    virtual AACFrame encode(const int16_t* pcmData, int samples, int64_t timestampUs = 0) = 0;

    // AudioSpecificConfig bytes for RTSP SDP
    virtual std::vector<uint8_t> getAudioSpecificConfig() const = 0;

    virtual int getSampleRate() const = 0;
    virtual int getChannels() const = 0;
    virtual int getFrameSize() const = 0;  // samples per encoded frame
    virtual bool isOpened() const = 0;
};

// Factory function declared in aac_encoder.h
std::unique_ptr<AACEncoder> createAACEncoder();

#endif  // AAC_ENCODER_H
