#ifndef H264_ENCODER_H
#define H264_ENCODER_H

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
#include <string>

class H264Encoder {
public:
    struct EncodedFrame {
        uint8_t* data;
        size_t size;
        bool keyframe;
        int64_t pts;
        int64_t dts;

        EncodedFrame() : data(nullptr), size(0), keyframe(false), pts(0), dts(0) {}

        EncodedFrame(void* new_data, size_t size, bool keyframe, int64_t pts, int64_t dts)
            : data(nullptr), size(size), keyframe(keyframe), pts(pts), dts(dts) {
            data = new uint8_t[size];
            if (data) {
                memcpy(data, new_data, size);
            }
        }

        EncodedFrame(const EncodedFrame& other)
            : data(nullptr), size(0), keyframe(other.keyframe), pts(other.pts), dts(other.dts) {
            if (other.size > 0 && other.data != nullptr) {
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
                if (other.size > 0 && other.data != nullptr) {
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

    virtual ~H264Encoder() {}

    virtual bool init(int width, int height, int fps = 30, int bitrate = 2000000) = 0;
    virtual void close() = 0;

    virtual EncodedFrame encode(const uint8_t* i420Data) = 0;
    virtual std::vector<EncodedFrame> encodeNals(const uint8_t* i420Data) = 0;

    virtual std::vector<uint8_t> getSPS() const = 0;
    virtual std::vector<uint8_t> getPPS() const = 0;

    virtual void forceKeyFrame() = 0;

    virtual bool isOpened() const = 0;
    virtual int getWidth() const = 0;
    virtual int getHeight() const = 0;
    virtual int getFPS() const = 0;
};

#endif // H264_ENCODER_H
