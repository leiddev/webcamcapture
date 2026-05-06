#include "rgb_converter.h"

std::unique_ptr<RgbConverter> createRgbConverter(RgbConverterType type) {
    switch (type) {
        case RgbConverterType::Rga:
        case RgbConverterType::Auto: {
            auto rga = std::make_unique<RgaRgbConverter>();
            if (rga->isAvailable()) {
                return rga;
            }
            if (type == RgbConverterType::Rga) {
                return rga;  // forced RGA but unavailable - let init fail downstream
            }
            return std::make_unique<LibyuvRgbConverter>();
        }
        case RgbConverterType::Libyuv:
        default:
            return std::make_unique<LibyuvRgbConverter>();
    }
}

