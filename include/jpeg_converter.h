#ifndef JPEG_CONVERTER_H
#define JPEG_CONVERTER_H

#include <cstdint>
#include <cstdlib>

class JpegConverter {
public:
    JpegConverter();
    ~JpegConverter();

    bool init(int width, int height);

    int getWidth() const { return width_; }
    int getHeight() const { return height_; }
    size_t getOutputSize() const { return outputSize_; }

    bool toYUV420P(const uint8_t* jpegData, size_t jpegSize, uint8_t* i420Out);

private:
    int width_;
    int height_;
    size_t outputSize_;
};

#endif // JPEG_CONVERTER_H
