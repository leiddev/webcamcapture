#ifndef RGB_CONVERTER_H
#define RGB_CONVERTER_H

#include <cstdint>
#include <memory>
#include <string>

#ifdef __linux__
#include "im2d_type.h"
#include "rga_buffer.h"
#endif

enum class RgbConverterType {
    Auto,    // prefer RGA, fallback to libyuv
    Libyuv,  // force libyuv
    Rga,     // force RGA
};

class RgbConverter {
public:
    virtual ~RgbConverter() = default;
    virtual bool init(int width, int height) = 0;
    virtual bool toYUV420P(const uint8_t* rgb24, uint8_t* yPlane, uint8_t* uPlane, uint8_t* vPlane) = 0;
    virtual std::string getName() const = 0;
    virtual bool isAvailable() const = 0;
};

class LibyuvRgbConverter : public RgbConverter {
public:
    bool init(int width, int height) override;
    bool toYUV420P(const uint8_t* rgb24, uint8_t* yPlane, uint8_t* uPlane, uint8_t* vPlane) override;
    std::string getName() const override { return "libyuv"; }
    bool isAvailable() const override { return true; }

private:
    int width_ = 0;
    int height_ = 0;
};

#ifdef __linux__
class RgaRgbConverter : public RgbConverter {
public:
    ~RgaRgbConverter() override;
    bool init(int width, int height) override;
    bool toYUV420P(const uint8_t* rgb24, uint8_t* yPlane, uint8_t* uPlane, uint8_t* vPlane) override;
    std::string getName() const override { return "RGA"; }
    bool isAvailable() const override;

private:
    int width_ = 0;
    int height_ = 0;
    int srcFormat_ = 0;
    int dstFormat_ = 0;

    RgaBuffer srcBuf_;
    RgaBuffer dstBuf_;
    rga_buffer_t srcImg_{};
    rga_buffer_t dstImg_{};
};
#else
class RgaRgbConverter : public RgbConverter {
public:
    bool init(int, int) override { return false; }
    bool toYUV420P(const uint8_t*, uint8_t*, uint8_t*, uint8_t*) override { return false; }
    std::string getName() const override { return "RGA"; }
    bool isAvailable() const override { return false; }
};
#endif

std::unique_ptr<RgbConverter> createRgbConverter(
    RgbConverterType type = RgbConverterType::Auto);

#endif // RGB_CONVERTER_H
