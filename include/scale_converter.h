#ifndef SCALE_CONVERTER_H
#define SCALE_CONVERTER_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#ifdef __linux__
#include "im2d_type.h"
#include "rga_buffer.h"
#endif

struct ScaledPic {
    uint8_t* data;
    int width;
    int height;
    int stride;  // = width * 3
    float scaleFactor;
};

enum class ScaleConverterType {
    Auto,    // prefer RGA, fallback to libyuv
    Libyuv,  // force libyuv
    Rga,     // force RGA
};

class ScaleConverter {
public:
    virtual ~ScaleConverter() = default;
    virtual bool init(int srcWidth, int srcHeight,
                      int dstWidth, int dstHeight) = 0;
    virtual bool init(int srcWidth, int srcHeight, float scaleFactor) = 0;
    virtual bool convert(const uint8_t* srcY, const uint8_t* srcU, const uint8_t* srcV, ScaledPic& out) = 0;
    virtual std::string getName() const = 0;
    virtual bool isAvailable() const = 0;
protected:
    int srcW_ = 0, srcH_ = 0, dstW_ = 0, dstH_ = 0;
    float scaleFactor_ = 1.0f;
};

class LibyuvScaleConverter : public ScaleConverter {
public:
    bool init(int srcWidth, int srcHeight,
              int dstWidth, int dstHeight) override;
    bool init(int srcWidth, int srcHeight, float scaleFactor);
    bool convert(const uint8_t* srcY, const uint8_t* srcU, const uint8_t* srcV, ScaledPic& out) override;
    std::string getName() const override { return "libyuv"; }
    bool isAvailable() const override { return true; }

private:
    std::vector<uint8_t> scaledBuf_;
    std::vector<uint8_t> rgbBuf_;
};

#ifdef __linux__
class RgaScaleConverter : public ScaleConverter {
public:
    ~RgaScaleConverter() override;
    bool init(int srcWidth, int srcHeight,
              int dstWidth, int dstHeight) override;
    bool init(int srcWidth, int srcHeight, float scaleFactor);
    bool convert(const uint8_t* srcY, const uint8_t* srcU, const uint8_t* srcV, ScaledPic& out) override;
    std::string getName() const override { return "RGA"; }
    bool isAvailable() const override;

private:
    int srcFormat_ = 0, dstFormat_ = 0;
    int srcW_ = 0, srcH_ = 0, dstW_ = 0, dstH_ = 0;
    float scaleFactor_ = 1.0f;

    RgaBuffer srcBuf_;
    RgaBuffer dstBuf_;
    rga_buffer_t srcImg_{}, dstImg_{};
};
#else
class RgaScaleConverter : public ScaleConverter {
public:
    bool init(int, int, int, int) override { return false; }
    bool init(int, int, float) override { return false; }
    bool convert(const uint8_t* srcY, const uint8_t* srcU, const uint8_t* srcV, ScaledPic&) override { return false; }
    std::string getName() const override { return "RGA"; }
    bool isAvailable() const override { return false; }
};
#endif

std::unique_ptr<ScaleConverter> createScaleConverter(
    ScaleConverterType type = ScaleConverterType::Auto);

#endif
