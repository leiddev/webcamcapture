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

inline void RGBtoYUV(uint8_t r, uint8_t g, uint8_t b, uint8_t& y, uint8_t& u, uint8_t& v) {
    y = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
    u = ((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128;
    v = ((112 * r - 94 * g - 18 * b + 128) >> 8) + 128;
}

OsdRenderer::OsdRenderer() : initialized_(false), ftLibrary_(nullptr), ftFace_(nullptr), rgbaBuffer_(nullptr) {
    for (int i = 0; i < kCacheSize; ++i) {
        cacheKeys_[i] = 0xFFFFFFFF;
        cacheAge_[i] = 0;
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
    text_ = text;
}

void OsdRenderer::renderTextToRGBA() {
    if (!initialized_ || text_.empty()) {
        renderWidth_ = 0;
        renderHeight_ = 0;
        return;
    }

    FT_Face face = static_cast<FT_Face>(ftFace_);
    FT_GlyphSlot slot = face->glyph;

    memset(rgbaBuffer_, 0, maxWidth_ * maxHeight_ * 4);

    int penX = posX_;
    int penY = posY_ + fontSize_;

    int minX = penX, maxX = penX, minY = posY_, maxY = posY_ + fontSize_;

    for (size_t i = 0; i < text_.size(); ++i) {
        unsigned int charCode = static_cast<unsigned char>(text_[i]);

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
                        rgbaBuffer_[idx + 0] = colorR_;
                        rgbaBuffer_[idx + 1] = colorG_;
                        rgbaBuffer_[idx + 2] = colorB_;
                        rgbaBuffer_[idx + 3] = alpha;
                    }
                }
            }
        }

        penX += slot->advance.x >> 6;
    }

    renderWidth_ = maxX - minX;
    renderHeight_ = maxY - minY;
}

void OsdRenderer::getYUVFromCache(uint8_t r, uint8_t g, uint8_t b, uint8_t& y, uint8_t& u, uint8_t& v) {
    // LRU cache for RGB to YUV conversion
    // cacheKeys_: stores RGB key packed as 0xRRGGBB
    // cacheAge_: 0 = oldest (will be evicted), kCacheSize-1 = most recently used
    //
    // Algorithm:
    // 1. Check cache hit: linear search through cacheKeys_
    // 2. On hit: return cached YUV, update ages (decrement all, set hit entry to max)
    // 3. On miss: compute YUV, find oldest entry (age=0), replace it, update ages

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
    if (!initialized_ || text_.empty() || !yuvData) {
        return;
    }

    renderTextToRGBA();

    if (renderWidth_ == 0 || renderHeight_ == 0) {
        return;
    }

    for (int y = 0; y < renderHeight_; ++y) {
        for (int x = 0; x < renderWidth_; ++x) {
            int frameY = posY_ + y;
            int frameX = posX_ + x;
            int idx = (frameY * maxWidth_ + frameX) * 4;
            uint8_t alpha = rgbaBuffer_[idx + 3];

            if (alpha > 16) {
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
