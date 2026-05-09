#ifndef H264_ENCODER_H
#define H264_ENCODER_H

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
#include <string>

#include "encoded_frame.h"

class H264Encoder {
public:
    virtual ~H264Encoder() {}

    virtual bool init(int width, int height, int fps = 30, int bitrate = 2000000) = 0;
    virtual void close() = 0;

    virtual EncodedFrame encode(const uint8_t* yPlane, const uint8_t* uPlane, const uint8_t* vPlane, int64_t timestampUs = 0) = 0;

    virtual std::vector<uint8_t> getSPS() const = 0;
    virtual std::vector<uint8_t> getPPS() const = 0;

    virtual void forceKeyFrame() = 0;

    virtual bool isOpened() const = 0;
    virtual int getWidth() const = 0;
    virtual int getHeight() const = 0;
    virtual int getFPS() const = 0;
};

#endif // H264_ENCODER_H
