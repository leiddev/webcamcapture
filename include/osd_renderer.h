#ifndef OSD_RENDERER_H
#define OSD_RENDERER_H

#include <string>
#include <cstdint>
#include <vector>

enum class OsdColor {
    White, Black, Red, Green, Blue, Yellow, Cyan, Magenta, Orange, Gray
};

struct OsdTextItem {
    std::string text;
    int posX;
    int posY;
    OsdColor color;
    int minX, minY, maxX, maxY;
};

class OsdRenderer {
public:
    OsdRenderer();
    ~OsdRenderer();

    bool init(const std::string& fontPath, int fontSize, int maxWidth, int maxHeight);
    void release();

    bool isInitialized() const { return initialized_; }

    void setText(const std::string& text);
    void setText(const std::string& text, int posX, int posY, OsdColor color);
    void clearTexts();
    void setPosition(int x, int y) { posX_ = x; posY_ = y; }
    void setColor(uint8_t r, uint8_t g, uint8_t b) { colorR_ = r; colorG_ = g; colorB_ = b; }

    void overlayToI420(uint8_t* yuvData, int width, int height);

    static std::string getDefaultFontPath();

private:
    void renderTextToRGBA();
    void getYUVFromCache(uint8_t r, uint8_t g, uint8_t b, uint8_t& y, uint8_t& u, uint8_t& v);

    struct YUVValue {
        uint8_t y, u, v;
    };

    static constexpr int kCacheSize = 16;
    uint32_t cacheKeys_[kCacheSize];
    YUVValue yuvCache_[kCacheSize];
    uint8_t cacheAge_[kCacheSize];

    bool initialized_ = false;
    void* ftLibrary_ = nullptr;
    void* ftFace_ = nullptr;

    std::vector<OsdTextItem> textItems_;
    std::string text_;
    int posX_ = 10;
    int posY_ = 10;
    uint8_t colorR_ = 255;
    uint8_t colorG_ = 255;
    uint8_t colorB_ = 255;

    int fontSize_ = 24;
    int maxWidth_ = 1280;
    int maxHeight_ = 720;

    uint8_t* rgbaBuffer_ = nullptr;
    int renderWidth_ = 0;
    int renderHeight_ = 0;
};

#endif // OSD_RENDERER_H
