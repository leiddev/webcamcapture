#ifndef YUV_CONVERTER_H
#define YUV_CONVERTER_H

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>

#include "libyuv/convert_from_argb.h"
#include "libyuv/convert.h"

class YuvConverter {
public:
    enum class OutputFormat {
        I420,
        NV12
    };

    YuvConverter();
    ~YuvConverter();

    bool init(int width, int height, OutputFormat format = OutputFormat::I420);

    int getWidth() const { return width_; }
    int getHeight() const { return height_; }
    OutputFormat getFormat() const { return format_; }
    size_t getOutputSize() const { return outputSize_; }

    bool convert(const uint8_t* srcData, int srcWidth, int srcHeight,
                 uint8_t* dstYuv);

    bool convertRgbToI420(const uint8_t* rgb24, uint8_t* i420Out);
    bool convertJpegToI420(const uint8_t* jpegData, size_t jpegSize,
                          uint8_t* i420Out);

    static size_t calculateI420Size(int width, int height);
    static size_t calculateNV12Size(int width, int height);

private:
    int width_;
    int height_;
    OutputFormat format_;
    size_t outputSize_;
};

inline size_t YuvConverter::calculateI420Size(int width, int height) {
    return static_cast<size_t>(width) * height * 3 / 2;
}

inline size_t YuvConverter::calculateNV12Size(int width, int height) {
    return static_cast<size_t>(width) * height * 3 / 2;
}

#endif // YUV_CONVERTER_H
