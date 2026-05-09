#ifndef JPEG_DECODER_H
#define JPEG_DECODER_H

#include <cstdint>
#include <cstdlib>
#include <memory>

class JpegDecoder {
public:
    virtual ~JpegDecoder() = default;
    virtual bool init(int width, int height) = 0;
    virtual int getWidth() const = 0;
    virtual int getHeight() const = 0;
    virtual bool toYUV420P(const uint8_t* jpegData, size_t jpegSize, uint8_t* yPlane, uint8_t *uPlane, uint8_t *vPlane) = 0;
};

#endif
