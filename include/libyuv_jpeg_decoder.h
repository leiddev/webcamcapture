#ifndef LIBYUV_JPEG_DECODER_H
#define LIBYUV_JPEG_DECODER_H

#include "jpeg_decoder.h"

#include <cstdint>

class LibyuvJpegDecoder : public JpegDecoder {
public:
    LibyuvJpegDecoder();
    ~LibyuvJpegDecoder() override;
    bool init(int width, int height) override;
    int getWidth() const override { return width_; }
    int getHeight() const override { return height_; }
    bool toYUV420P(const uint8_t* jpegData, size_t jpegSize, uint8_t* i420Out) override;
private:
    int width_;
    int height_;
};

#endif