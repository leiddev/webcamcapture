#ifndef OSD_RENDERER_H
#define OSD_RENDERER_H

#include <string>
#include <cstdint>
#include <vector>

enum class OsdColor {
    White, Black, Red, Green, Blue, Yellow, Cyan, Magenta, Orange, Gray,
    Auto,
    ColorCount
};

struct YUVValue {
    uint8_t y, u, v;
};

static const YUVValue kColorToYUV[static_cast<int>(OsdColor::ColorCount)] = {
    {235, 128, 128},  // White
    {16, 128, 128},  // Black
    {81, 90, 240},   // Red
    {149, 43, 21},   // Green
    {41, 240, 110},  // Blue
    {210, 16, 146},  // Yellow
    {170, 166, 16},  // Cyan
    {106, 202, 222}, // Magenta
    {203, 104, 151}, // Orange
    {149, 128, 128}, // Gray
    {235, 128, 128}, // Auto (default white, actual color determined at overlay time)
};

inline YUVValue GetYUVFromColor(OsdColor color) {
    return kColorToYUV[static_cast<int>(color)];
}

struct OsdTextItem {
    std::string text;
    int posX;
    int posY;
    OsdColor color;
    int fontSize = 24;
    int minX, minY, maxX, maxY;
};

struct OsdLineItem {
    int startX, startY;
    int endX, endY;
    OsdColor color;
    int lineWidth = 1;
    int minX, minY, maxX, maxY;
};

class OsdRenderer {
public:
    OsdRenderer();
    ~OsdRenderer();

    bool init(const std::string& fontPath, int maxWidth, int maxHeight);
    void release();

    bool isInitialized() const { return initialized_; }

    void setText(const std::string& text, int posX, int posY, OsdColor color, int fontSize = 24);
    void clearTexts();
    void setLine(int startX, int startY, int endX, int endY, OsdColor color, int lineWidth = 1);
    void setRect(int x1, int y1, int x2, int y2, OsdColor color, int lineWidth = 1);
    void clearLines();

    void render();
    void overlayToI420(uint8_t* yPlane, uint8_t* uPlane, uint8_t* vPlane, int width, int height);

    static std::string getDefaultFontPath();

private:
    void renderTextToAlpha();
    void renderLineToAlpha();

    bool initialized_ = false;
    void* ftLibrary_ = nullptr;
    void* ftFace_ = nullptr;

    std::vector<OsdTextItem> textItems_;
    std::vector<OsdLineItem> lineItems_;

    int currentFontSize_ = 0;
    int maxWidth_ = 1280;
    int maxHeight_ = 720;

    uint8_t* alphaBuffer_ = nullptr;
    int renderWidth_ = 0;
    int renderHeight_ = 0;
};

#endif // OSD_RENDERER_H
