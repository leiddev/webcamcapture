/**
 * @file osd_renderer.cpp
 * @brief OSD (On-Screen Display) renderer implementation
 *
 * Renders text, lines, and rectangles overlay on video frames using
 * FreeType2 for font rendering and I420/YUV color space conversion.
 *
 * Key features:
 * - UTF-8 text rendering with customizable font, size, and position
 * - Line and rectangle drawing with variable line width
 * - Auto color mode: intelligently chooses black or white text
 *   based on background brightness (samples 8x8 grid)
 * - Alpha blending with I420 video frames
 * - Bounding box tracking for efficient overlay processing
 *
 * Rendering pipeline:
 * 1. setText/setLine/setRect - queue OSD items
 * 2. render() - rasterize to alpha buffer
 * 3. overlayToI420() - blend onto I420 frame
 * 4. clearTexts()/clearLines() - reset for next frame
 *
 * Color support:
 * - OsdColor::White  - YUV (255, 128, 128)
 * - OsdColor::Black  - YUV (16, 128, 128)
 * - OsdColor::Red    - YUV (76, 84, 255)
 * - OsdColor::Green  - YUV (149, 43, 21)
 * - OsdColor::Blue   - YUV (29, 214, 107)
 * - OsdColor::Yellow - YUV (210, 16, 107)
 * - OsdColor::Auto   - auto-select based on background luminance
 *
 * Font discovery:
 * - Windows: Checks simhei.ttf, arial.ttf, msyh.ttc in Fonts directory
 * - Linux: Checks NotoSansCJK, DejaVuSans, LiberationSans, FreeSans
 * - macOS: Checks Helvetica, PingFang
 *
 * Usage example:
 *     OsdRenderer renderer;
 *     renderer.init("path/to/font.ttf", 1920, 1080);
 *
 *     renderer.setText("Camera 1", 50, 50, OsdColor::White, 32);
 *     renderer.setRect(40, 40, 200, 90, OsdColor::White, 2);
 *
 *     renderer.render();
 *     renderer.overlayToI420(yuvData, 1920, 1080);
 *
 *     renderer.clearTexts();
 *     renderer.clearLines();
 */

#include "osd_renderer.h"
#include <ft2build.h>
#include FT_FREETYPE_H

#include <iostream>
#include <cstring>
#include <ctime>
#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#include <shlwapi.h>
#pragma comment(lib, "shlwapi.lib")
#else
#include <unistd.h>
#include <sys/stat.h>
#endif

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

OsdRenderer::OsdRenderer() : initialized_(false), ftLibrary_(nullptr), ftFace_(nullptr), alphaBuffer_(nullptr) {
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
    if (alphaBuffer_) {
        delete[] alphaBuffer_;
        alphaBuffer_ = nullptr;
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

bool OsdRenderer::init(const std::string& fontPath, int maxWidth, int maxHeight) {
    if (initialized_) {
        release();
    }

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

    alphaBuffer_ = new uint8_t[maxWidth_ * maxHeight_];

    initialized_ = true;
    std::cout << "OSD: Initialized with font: " << actualFontPath << std::endl;
    return true;
}

void OsdRenderer::setText(const std::string& text, int posX, int posY, OsdColor color, int fontSize) {
    OsdTextItem item;
    item.text = text;
    item.posX = posX;
    item.posY = posY;
    item.color = color;
    item.fontSize = fontSize;
    item.minX = 0;
    item.minY = 0;
    item.maxX = 0;
    item.maxY = 0;
    textItems_.push_back(item);
}

void OsdRenderer::clearTexts() {
    textItems_.clear();
}

void OsdRenderer::setLine(int startX, int startY, int endX, int endY, OsdColor color, int lineWidth) {
    OsdLineItem item;
    item.startX = startX;
    item.startY = startY;
    item.endX = endX;
    item.endY = endY;
    item.color = color;
    item.lineWidth = lineWidth;
    item.minX = 0;
    item.minY = 0;
    item.maxX = 0;
    item.maxY = 0;
    lineItems_.push_back(item);
}

void OsdRenderer::clearLines() {
    lineItems_.clear();
}

void OsdRenderer::setRect(int x1, int y1, int x2, int y2, OsdColor color, int lineWidth) {
    setLine(x1, y1, x2, y1, color, lineWidth);  // top edge
    setLine(x1, y2, x2, y2, color, lineWidth);  // bottom edge
    setLine(x1, y1, x1, y2, color, lineWidth);  // left edge
    setLine(x2, y1, x2, y2, color, lineWidth);  // right edge
}

void OsdRenderer::render() {
    memset(alphaBuffer_, 0, maxWidth_ * maxHeight_);
    renderTextToAlpha();
    renderLineToAlpha();
}

// Bresenham's line algorithm with variable line width
void OsdRenderer::renderLineToAlpha() {
    if (!initialized_ || lineItems_.empty()) {
        return;
    }

    int globalMinX = maxWidth_;
    int globalMinY = maxHeight_;
    int globalMaxX = 0;
    int globalMaxY = 0;

    for (auto& item : lineItems_) {
        int x0 = item.startX;
        int y0 = item.startY;
        int x1 = item.endX;
        int y1 = item.endY;
        int lineWidth = item.lineWidth;

        int minX = std::min(x0, x1) - lineWidth;
        int maxX = std::max(x0, x1) + lineWidth;
        int minY = std::min(y0, y1) - lineWidth;
        int maxY = std::max(y0, y1) + lineWidth;

        int dx = std::abs(x1 - x0);
        int dy = std::abs(y1 - y0);
        int sx = (x0 < x1) ? 1 : -1;
        int sy = (y0 < y1) ? 1 : -1;
        int err = dx - dy;

        while (true) {
            for (int wy = -lineWidth + 1; wy < lineWidth; ++wy) {
                for (int wx = -lineWidth + 1; wx < lineWidth; ++wx) {
                    int x = x0 + wx;
                    int y = y0 + wy;
                    if (x >= 0 && x < maxWidth_ && y >= 0 && y < maxHeight_) {
                        int idx = y * maxWidth_ + x;
                        if (alphaBuffer_[idx] == 0) {
                            alphaBuffer_[idx] = 255;
                        }
                    }
                }
            }

            if (x0 == x1 && y0 == y1) break;
            int e2 = 2 * err;
            if (e2 > -dy) { err -= dy; x0 += sx; }
            if (e2 < dx) { err += dx; y0 += sy; }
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

    if (globalMinX < renderWidth_) renderWidth_ = globalMaxX - globalMinX;
    if (globalMinY < renderHeight_) renderHeight_ = globalMaxY - globalMinY;
    if (globalMaxX > renderWidth_) renderWidth_ = globalMaxX - globalMinX;
    if (globalMaxY > renderHeight_) renderHeight_ = globalMaxY - globalMinY;
}

void OsdRenderer::renderTextToAlpha() {
    if (!initialized_ || textItems_.empty()) {
        renderWidth_ = 0;
        renderHeight_ = 0;
        return;
    }

    FT_Face face = static_cast<FT_Face>(ftFace_);
    FT_GlyphSlot slot = face->glyph;

    int globalMinX = maxWidth_;
    int globalMinY = maxHeight_;
    int globalMaxX = 0;
    int globalMaxY = 0;

    for (auto& item : textItems_) {
        if (item.text.empty()) {
            continue;
        }

        if (item.fontSize != currentFontSize_) {
            FT_Set_Pixel_Sizes(face, 0, item.fontSize);
            currentFontSize_ = item.fontSize;
        }

        int penX = item.posX;
        int penY = item.posY + item.fontSize;

        int minX = penX, maxX = penX, minY = item.posY, maxY = item.posY + item.fontSize;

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
                        int idx = y * maxWidth_ + x;
                        uint8_t alpha = bm->buffer[row * bm->width + col];
                        if (alpha > 0) {
                            alphaBuffer_[idx] = alpha;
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

void OsdRenderer::overlayToI420(uint8_t* yuvData, int width, int height) {
    if (!initialized_ || (textItems_.empty() && lineItems_.empty()) || !yuvData) {
        return;
    }

    if (renderWidth_ == 0 || renderHeight_ == 0) {
        return;
    }

    for (const auto& item : textItems_) {
        if (item.text.empty() || item.maxX <= item.minX || item.maxY <= item.minY) {
            continue;
        }

        const int kAutoColorThreshold = 200;  // Y >= 200: bright background -> black text
        const int kSampleGridSize = 8;         // 8x8 = 64 sampling points

        const bool useAutoColor = (item.color == OsdColor::Auto);
        uint8_t Y, U, V;

        if (useAutoColor) {
            // Sample multiple key points within the text bounding box to evaluate
            // background brightness. Uses a grid-based sampling approach.
            long long sumY = 0;
            int count = 0;

            int w = item.maxX - item.minX;
            int h = item.maxY - item.minY;

            // Sample points evenly distributed across the text region
            for (int gy = 0; gy < kSampleGridSize; ++gy) {
                int sampleY = item.minY + (h * gy / (kSampleGridSize - 1));
                if (sampleY < item.minY) sampleY = item.minY;
                if (sampleY >= item.maxY) sampleY = item.maxY - 1;

                for (int gx = 0; gx < kSampleGridSize; ++gx) {
                    int sampleX = item.minX + (w * gx / (kSampleGridSize - 1));
                    if (sampleX < item.minX) sampleX = item.minX;
                    if (sampleX >= item.maxX) sampleX = item.maxX - 1;

                    int frameX = sampleX;
                    int frameY = sampleY;

                    if (frameX >= 0 && frameX < width && frameY >= 0 && frameY < height) {
                        int yIdx = frameY * width + frameX;
                        sumY += yuvData[yIdx];
                        ++count;
                    }
                }
            }

            // Determine text color based on average background luminance
            // Y >= threshold: bright background -> use black text (Y=16)
            // Y < threshold: dark background -> use white text (Y=235)
            uint8_t avgY = (count > 0) ? static_cast<uint8_t>(sumY / count) : 128;
            if (avgY >= kAutoColorThreshold) {
                Y = 16;   // Black
                U = 128;
                V = 128;
            } else {
                Y = 235;  // White
                U = 128;
                V = 128;
            }
        } else {
            YUVValue yuv = GetYUVFromColor(item.color);
            Y = yuv.y;
            U = yuv.u;
            V = yuv.v;
        }

        for (int y = item.minY; y < item.maxY; ++y) {
            for (int x = item.minX; x < item.maxX; ++x) {
                if (x < 0 || x >= maxWidth_ || y < 0 || y >= maxHeight_) {
                    continue;
                }

                int idx = y * maxWidth_ + x;
                uint8_t alpha = alphaBuffer_[idx];

                if (alpha > 16) {
                    int frameX = x;
                    int frameY = y;

                    if (frameX >= 0 && frameX < width && frameY >= 0 && frameY < height) {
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

    for (const auto& item : lineItems_) {
        if (item.maxX <= item.minX || item.maxY <= item.minY) {
            continue;
        }

        YUVValue yuv = GetYUVFromColor(item.color);
        uint8_t Y = yuv.y;
        uint8_t U = yuv.u;
        uint8_t V = yuv.v;

        for (int y = item.minY; y < item.maxY; ++y) {
            for (int x = item.minX; x < item.maxX; ++x) {
                if (x < 0 || x >= maxWidth_ || y < 0 || y >= maxHeight_) {
                    continue;
                }

                int idx = y * maxWidth_ + x;
                uint8_t alpha = alphaBuffer_[idx];

                if (alpha > 16) {
                    int frameX = x;
                    int frameY = y;

                    if (frameX >= 0 && frameX < width && frameY >= 0 && frameY < height) {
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
