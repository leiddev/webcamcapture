#ifndef RGB_CONVERTER_H
#define RGB_CONVERTER_H

#include <cstdint>
#include <cstdlib>

class RgbConverter {
public:
    RgbConverter();
    ~RgbConverter();

    bool init(int width, int height);

    int getWidth() const { return width_; }
    int getHeight() const { return height_; }
    size_t getOutputSize() const { return outputSize_; }

    bool toYUV420P(const uint8_t* rgb24, uint8_t* i420Out);

private:
    int width_;
    int height_;
    size_t outputSize_;
};

#endif // RGB_CONVERTER_H
