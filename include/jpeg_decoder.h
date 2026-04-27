#ifndef JPEG_DECODER_H
#define JPEG_DECODER_H

#include <cstdint>
#include <cstdlib>

class JpegDecoder {
public:
    JpegDecoder();
    ~JpegDecoder();

    bool init(int width, int height);

    int getWidth() const { return width_; }
    int getHeight() const { return height_; }

    bool toYUV420P(const uint8_t* jpegData, size_t jpegSize, uint8_t* i420Out);

private:
    int width_;
    int height_;
};

#endif // JPEG_DECODER_H
