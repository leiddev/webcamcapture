#ifndef JPEG_DECODER_FACTORY_H
#define JPEG_DECODER_FACTORY_H

#include <memory>

enum class JpegDecoderType { LIBYUV, ROCKCHIP_MPP };

class JpegDecoder;

class JpegDecoderFactory {
public:
    static std::unique_ptr<JpegDecoder> create(JpegDecoderType type);
};

#endif
