#include "osd_renderer.h"
#include <ft2build.h>
#include FT_FREETYPE_H

#include <iostream>
#include <cstring>
#include <ctime>

#ifdef _WIN32
#include <windows.h>
#include <shlwapi.h>
#pragma comment(lib, "shlwapi.lib")
#else
#include <unistd.h>
#include <sys/stat.h>
#endif

// Convert one RGB pixel to limited-range YUV (BT.601) using integer arithmetic.
//
// - Input:  `r`, `g`, `b` in [0, 255].
// - Output: `y` in [16, 235], `u`/`v` in [16, 240] (centered at 128).
//
// Note:
// - The coefficients (66, 129, 25, etc.) are BT.601 weights scaled by 256.
// - This stays fully integer-based with proper rounding (fast for per-pixel paths).
inline void RGBtoYUV(uint8_t r, uint8_t g, uint8_t b, uint8_t& y, uint8_t& u, uint8_t& v) {
    y = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
    u = ((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128;
    v = ((112 * r - 94 * g - 18 * b + 128) >> 8) + 128;
}

inline void OsdColorToRGB(OsdColor color, uint8_t& r, uint8_t& g, uint8_t& b) {
    switch (color) {
        case OsdColor::White:   r = 255; g = 255; b = 255; break;
        case OsdColor::Black:   r = 0;   g = 0;   b = 0;   break;
        case OsdColor::Red:     r = 255; g = 0;   b = 0;   break;
        case OsdColor::Green:   r = 0;   g = 255; b = 0;   break;
        case OsdColor::Blue:    r = 0;   g = 0;   b = 255; break;
        case OsdColor::Yellow:  r = 255; g = 255; b = 0;   break;
        case OsdColor::Cyan:    r = 0;   g = 255; b = 255; break;
        case OsdColor::Magenta: r = 255; g = 0;   b = 255; break;
        case OsdColor::Orange:  r = 255; g = 165; b = 0;   break;
        case OsdColor::Gray:    r = 128; g = 128; b = 128; break;
        default:                r = 255; g = 255; b = 255; break;
    }
}

static FT_UInt decodeUTF8(const std::string& text, size_t& pos) {
    // Decode one Unicode code point from a UTF-8 string.
    //
    // - Input:  `text` in UTF-8, and `pos` pointing to the first byte of the next character.
    // - Output: Returns the decoded Unicode code point (as FT_UInt) and advances `pos`
    //           to the start byte of the following UTF-8 character.
    //
    // UTF-8 byte patterns:
    // - 0xxxxxxx                          : 1-byte ASCII
    // - 110xxxxx 10xxxxxx                 : 2-byte sequence
    // - 1110xxxx 10xxxxxx 10xxxxxx        : 3-byte sequence
    // - 11110xxx 10xxxxxx 10xxxxxx 10xxxxxx : 4-byte sequence
    //
    // Note:
    // - This function is intentionally lightweight for OSD text rendering.
    // - On invalid leading bytes, it falls back to consuming 1 byte and returning it.
    unsigned char c = text[pos];
    if (c < 0x80) {
        return text[pos++];
    }

    FT_UInt codepoint;
    size_t remaining;

    if ((c & 0xE0) == 0xC0) {
        remaining = 1;
        codepoint = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
        remaining = 2;
        codepoint = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
        remaining = 3;
        codepoint = c & 0x07;
    } else {
        return text[pos++];
    }

    for (size_t i = 0; i < remaining; ++i) {
        codepoint = (codepoint << 6) | (text[++pos] & 0x3F);
    }
    ++pos; // <-- advance to next UTF-8 character start
    return codepoint;
}

OsdRenderer::OsdRenderer() : initialized_(false), ftLibrary_(nullptr), ftFace_(nullptr), rgbaBuffer_(nullptr) {
    for (int i = 0; i < kCacheSize; ++i) {
        cacheKeys_[i] = 0xFFFFFFFF;
        cacheAge_[i] = 0;
        yuvCache_[i] = { 0, 0, 0 };
    }
}

OsdRenderer::~OsdRenderer() {
    release();
}

void OsdRenderer::release() {
    if (ftFace_) {
        FT_Done_Face(static_cast<FT_Face>(ftFace_));
        ftFace_ = nullptr;
    }
    if (ftLibrary_) {
        FT_Done_FreeType(static_cast<FT_Library>(ftLibrary_));
        ftLibrary_ = nullptr;
    }
    if (rgbaBuffer_) {
        delete[] rgbaBuffer_;
        rgbaBuffer_ = nullptr;
    }
    initialized_ = false;
}

std::string OsdRenderer::getDefaultFontPath() {
#ifdef _WIN32
    char windir[MAX_PATH];
    if (GetWindowsDirectoryA(windir, MAX_PATH)) {
        std::string fontPath = std::string(windir) + "\\Fonts\\simhei.ttf";
        if (PathFileExistsA(fontPath.c_str())) {
            return fontPath;
        }
        fontPath = std::string(windir) + "\\Fonts\\arial.ttf";
        if (PathFileExistsA(fontPath.c_str())) {
            return fontPath;
        }
        fontPath = std::string(windir) + "\\Fonts\\msyh.ttc";
        if (PathFileExistsA(fontPath.c_str())) {
            return fontPath;
        }
    }
    return "";
#else
    const char* fontPaths[] = {
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/freefont/FreeSans.ttf",
        "/System/Library/Fonts/Helvetica.ttc",
        "/System/Library/Fonts/PingFang.ttc"
    };
    for (const auto& path : fontPaths) {
        if (access(path, R_OK) == 0) {
            return path;
        }
    }
    return "";
#endif
}

bool OsdRenderer::init(const std::string& fontPath, int fontSize, int maxWidth, int maxHeight) {
    if (initialized_) {
        release();
    }

    fontSize_ = fontSize;
    maxWidth_ = maxWidth;
    maxHeight_ = maxHeight;

    std::string actualFontPath = fontPath;
    if (actualFontPath.empty()) {
        actualFontPath = getDefaultFontPath();
        if (actualFontPath.empty()) {
            std::cerr << "OSD: No font file found" << std::endl;
            return false;
        }
    }

    FT_Library library = nullptr;
    if (FT_Init_FreeType(&library)) {
        std::cerr << "OSD: Failed to initialize FreeType library" << std::endl;
        return false;
    }
    ftLibrary_ = library;

    FT_Face face = nullptr;
    if (FT_New_Face(library, actualFontPath.c_str(), 0, &face)) {
        std::cerr << "OSD: Failed to load font file: " << actualFontPath << std::endl;
        FT_Done_FreeType(library);
        ftLibrary_ = nullptr;
        return false;
    }
    ftFace_ = face;

    FT_Set_Pixel_Sizes(face, 0, fontSize);

    rgbaBuffer_ = new uint8_t[maxWidth_ * maxHeight_ * 4];

    initialized_ = true;
    std::cout << "OSD: Initialized with font: " << actualFontPath << std::endl;
    return true;
}

void OsdRenderer::setText(const std::string& text) {
    OsdTextItem item;
    item.text = text;
    item.posX = posX_;
    item.posY = posY_;
    item.color = OsdColor::White;
    item.minX = 0;
    item.minY = 0;
    item.maxX = 0;
    item.maxY = 0;
    textItems_.push_back(item);
}

void OsdRenderer::setText(const std::string& text, int posX, int posY, OsdColor color) {
    OsdTextItem item;
    item.text = text;
    item.posX = posX;
    item.posY = posY;
    item.color = color;
    item.minX = 0;
    item.minY = 0;
    item.maxX = 0;
    item.maxY = 0;
    textItems_.push_back(item);
}

void OsdRenderer::clearTexts() {
    textItems_.clear();
}

void OsdRenderer::renderTextToRGBA() {
    if (!initialized_ || textItems_.empty()) {
        renderWidth_ = 0;
        renderHeight_ = 0;
        return;
    }

    FT_Face face = static_cast<FT_Face>(ftFace_);
    FT_GlyphSlot slot = face->glyph;

    memset(rgbaBuffer_, 0, maxWidth_ * maxHeight_ * 4);

    int globalMinX = maxWidth_;
    int globalMinY = maxHeight_;
    int globalMaxX = 0;
    int globalMaxY = 0;

    for (auto& item : textItems_) {
        if (item.text.empty()) {
            continue;
        }

        uint8_t r, g, b;
        OsdColorToRGB(item.color, r, g, b);

        int penX = item.posX;
        int penY = item.posY + fontSize_;

        int minX = penX, maxX = penX, minY = item.posY, maxY = item.posY + fontSize_;

        for (size_t i = 0; i < item.text.size(); ) {
            FT_UInt charCode = decodeUTF8(item.text, i);

            if (FT_Load_Char(face, charCode, FT_LOAD_RENDER)) {
                continue;
            }

            FT_Bitmap* bm = &slot->bitmap;
            int bx = penX + slot->bitmap_left;
            int by = penY - slot->bitmap_top;

            if (bx < minX) minX = bx;
            if (bx + static_cast<int>(bm->width) > maxX) maxX = bx + static_cast<int>(bm->width);
            if (by < minY) minY = by;
            if (by + static_cast<int>(bm->rows) > maxY) maxY = by + static_cast<int>(bm->rows);

            for (unsigned int row = 0; row < bm->rows; ++row) {
                for (unsigned int col = 0; col < bm->width; ++col) {
                    int x = bx + col;
                    int y = by + row;
                    if (x >= 0 && x < maxWidth_ && y >= 0 && y < maxHeight_) {
                        int idx = (y * maxWidth_ + x) * 4;
                        uint8_t alpha = bm->buffer[row * bm->width + col];
                        if (alpha > 0) {
                            rgbaBuffer_[idx + 0] = r;
                            rgbaBuffer_[idx + 1] = g;
                            rgbaBuffer_[idx + 2] = b;
                            rgbaBuffer_[idx + 3] = alpha;
                        }
                    }
                }
            }

            penX += slot->advance.x >> 6;
        }

        item.minX = minX;
        item.minY = minY;
        item.maxX = maxX;
        item.maxY = maxY;

        if (minX < globalMinX) globalMinX = minX;
        if (minY < globalMinY) globalMinY = minY;
        if (maxX > globalMaxX) globalMaxX = maxX;
        if (maxY > globalMaxY) globalMaxY = maxY;
    }

    renderWidth_ = globalMaxX - globalMinX;
    renderHeight_ = globalMaxY - globalMinY;
}

void OsdRenderer::getYUVFromCache(uint8_t r, uint8_t g, uint8_t b, uint8_t& y, uint8_t& u, uint8_t& v) {
    // LRU cache for RGB -> YUV conversion.
    //
    // - `cacheKeys_`: packed RGB key as 0xRRGGBB
    // - `cacheAge_`:  0 = oldest (evict first), kCacheSize-1 = most recently used
    //
    // Algorithm:
    // - Check cache hit: linear search over `cacheKeys_`
    // - On hit: return cached YUV and refresh ages (decrement newer entries, set hit to max)
    // - On miss: compute YUV, evict the oldest entry (age=0), insert, then refresh ages

    uint32_t key = (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b;

    for (int i = 0; i < kCacheSize; ++i) {
        if (cacheKeys_[i] == key) {
            y = yuvCache_[i].y;
            u = yuvCache_[i].u;
            v = yuvCache_[i].v;

            for (int j = 0; j < kCacheSize; ++j) {
                if (cacheAge_[j] > cacheAge_[i]) {
                    cacheAge_[j]--;
                }
            }
            cacheAge_[i] = kCacheSize - 1;
            return;
        }
    }

    RGBtoYUV(r, g, b, y, u, v);

    int evictIdx = 0;
    for (int i = 1; i < kCacheSize; ++i) {
        if (cacheAge_[i] < cacheAge_[evictIdx]) {
            evictIdx = i;
        }
    }

    cacheKeys_[evictIdx] = key;
    yuvCache_[evictIdx].y = y;
    yuvCache_[evictIdx].u = u;
    yuvCache_[evictIdx].v = v;

    for (int i = 0; i < kCacheSize; ++i) {
        if (cacheAge_[i] > 0) {
            cacheAge_[i]--;
        }
    }
    cacheAge_[evictIdx] = kCacheSize - 1;
}

void OsdRenderer::overlayToI420(uint8_t* yuvData, int width, int height) {
    if (!initialized_ || textItems_.empty() || !yuvData) {
        return;
    }

    renderTextToRGBA();

    if (renderWidth_ == 0 || renderHeight_ == 0) {
        return;
    }

    for (const auto& item : textItems_) {
        if (item.text.empty() || item.maxX <= item.minX || item.maxY <= item.minY) {
            continue;
        }

        for (int y = item.minY; y < item.maxY; ++y) {
            for (int x = item.minX; x < item.maxX; ++x) {
                if (x < 0 || x >= maxWidth_ || y < 0 || y >= maxHeight_) {
                    continue;
                }

                int idx = (y * maxWidth_ + x) * 4;
                uint8_t alpha = rgbaBuffer_[idx + 3];

                if (alpha > 16) {
                    int frameX = x;
                    int frameY = y;

                    if (frameX >= 0 && frameX < width && frameY >= 0 && frameY < height) {
                        uint8_t r = rgbaBuffer_[idx + 0];
                        uint8_t g = rgbaBuffer_[idx + 1];
                        uint8_t b = rgbaBuffer_[idx + 2];

                        uint8_t Y, U, V;
                        getYUVFromCache(r, g, b, Y, U, V);

                        int yIdx = frameY * width + frameX;
                        yuvData[yIdx] = Y;

                        if ((frameX % 2 == 0) && (frameY % 2 == 0)) {
                            int uvWidth = width / 2;
                            int uvIdx = width * height + (frameY / 2) * uvWidth + (frameX / 2);
                            yuvData[uvIdx] = U;
                            yuvData[width * height / 4 + uvIdx] = V;
                        }
                    }
                }
            }
        }
    }
}
