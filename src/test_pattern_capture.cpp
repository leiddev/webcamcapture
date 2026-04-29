// test_pattern_capture.cpp
// Generates a virtual color-bar test pattern as a stand-in for a physical camera.
// Used for debugging, CI/CD pipelines, and environments where no real camera is available.
//
// Output format: BGR888, 8 vertical bars of equal width (White, Yellow, Cyan, Green,
// Magenta, Red, Blue, Black).  Frame timing uses a two-phase approach (sleep + spin-wait)
// to achieve close-to-target FPS without burning CPU cycles during the long idle portion
// of each frame interval.

#include "test_pattern_capture.h"
#include "webcam_frame.h"
#include <cstdio>
#include <algorithm>

static constexpr std::array<std::array<uint8_t, 3>, 8> kColors = { {
    {255, 255, 255},  // White
    {255, 255,   0},  // Yellow
    {  0, 255, 255},  // Cyan
    {  0, 255,   0},  // Green
    {255,   0, 255},  // Magenta
    {255,   0,   0},  // Red
    {  0,   0, 255},  // Blue
    {  0,   0,   0}   // Black
} };

TestPatternCapture::TestPatternCapture(const WebcamConfig& config)
    : WebcamCaptureImpl(config) {
    open();
}

// Destructor: release resources.  No-op since there is no hardware handle to close.
TestPatternCapture::~TestPatternCapture() {
    release();
}

// open: Initialise the virtual capture device.
// Triggers a buffer rebuild in case the configured resolution has changed since the last
// call.  Idempotent: calling when already open is a no-op.
bool TestPatternCapture::open() {
    if (opened_) return true;

    rebuildBuffer_();
    opened_ = true;
    firstFrame_ = true;
    return true;
}

// rebuildBuffer_: Render the colour-bar pattern into the internal pixel buffer.
// No allocation is performed when the resolution has not changed and the buffer already
// exists (cachedWidth_/cachedHeight_ guard).  The image is divided into 8 equal vertical
// bands; each band is filled with one BGR colour from kColors.
void TestPatternCapture::rebuildBuffer_() {
    if (cachedWidth_ == width && cachedHeight_ == height && !buffer_.empty()) {
        return;
    }

    buffer_.assign(width * height * 3, 0);
    const int barWidth = width / 8;

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            int bar = std::min(x / barWidth, 7);
            auto& c = kColors[bar];
            size_t idx = static_cast<size_t>(y) * width * 3 + x * 3;
            // kColors stores colours in RGB order; cast to BGR for the output format.
            buffer_[idx]     = c[2]; // Blue
            buffer_[idx + 1] = c[1]; // Green
            buffer_[idx + 2] = c[0]; // Red
        }
    }

    cachedWidth_  = width;
    cachedHeight_ = height;
}

// read: Deliver the next colour-bar frame.
// Enforces the configured FPS by waiting until the target frame time is reached (see the
// two-phase timing comment above).  The first call always returns immediately (no delay).
// After waiting, rebuildBuffer_() is called to ensure the pixel data reflects any
// resolution change, then a deep copy is wrapped into `frame`.
bool TestPatternCapture::read(WebcamFrame& frame) {
    if (!opened_) return false;

    // Frame timing control: wait until the target frame time is reached.
    //
    // Phase 1 - Coarse adjustment (sleep):
    //   Use sleep_for to idle the thread while the remaining time is still large (>2ms).
    //   The 0.7 multiplier intentionally wakes up slightly earlier than the target,
    //   compensating for the OS scheduler's wake-up latency (typically 1-15ms on Windows).
    //
    // Phase 2 - Fine adjustment (spin-wait):
    //   Once the remaining time drops to 2ms or less, switch to a busy-wait loop using
    //   yield().  This guarantees sub-millisecond precision because it does not rely on
    //   the OS sleep timer, which only has ~1ms granularity at best.
    //
    // By separating coarse and fine phases, the thread consumes almost no CPU during
    // the bulk of the wait, yet still lands very close to the exact target time.
    if (!firstFrame_) {
        auto interval = std::chrono::milliseconds(1000 / fps);
        auto now = std::chrono::steady_clock::now();
        auto targetTime = lastFrameTime_ + interval;
        auto remaining = targetTime - now;

        if (remaining > std::chrono::milliseconds(2)) {
            std::this_thread::sleep_for(remaining * 0.7);
        }
        while (std::chrono::steady_clock::now() < targetTime) {
            std::this_thread::yield();
        }
    }
    lastFrameTime_ = std::chrono::steady_clock::now();
    firstFrame_ = false;

    rebuildBuffer_();

    frame = WebcamFrame(buffer_.data(), buffer_.size(),
                        width, height, 3,
                        std::chrono::duration_cast<std::chrono::microseconds>(
                            lastFrameTime_.time_since_epoch()).count(),
                        false);
    return !frame.empty();
}

// grab: Pull the next frame into the internal buffer (currentFrame_).
// Convenience wrapper matching the cv::VideoCapture grab/retrieve split.
bool TestPatternCapture::grab() {
    return read(currentFrame_);
}

// retrieve: Return the most recent frame stored by grab().
bool TestPatternCapture::retrieve(WebcamFrame& frame) {
    frame = currentFrame_;
    return !frame.empty();
}

// get: Read a capture property.
// Supports CAP_PROP_FRAME_WIDTH, CAP_PROP_FRAME_HEIGHT, CAP_PROP_FPS, and
// CAP_PROP_FORMAT (returns the PixelFormat enum value).
double TestPatternCapture::get(int propId) const {
    switch (propId) {
        case CAP_PROP_FRAME_WIDTH:  return width;
        case CAP_PROP_FRAME_HEIGHT: return height;
        case CAP_PROP_FPS:          return fps;
        case CAP_PROP_FORMAT:       return static_cast<double>(pixelFormat);
        default:                     return 0;
    }
}

// set: Modify a capture property.
// Changing width or height invalidates the pixel buffer and triggers rebuild.
// FPS is clamped to a minimum of 1 to avoid division-by-zero in the timing logic.
bool TestPatternCapture::set(int propId, double value) {
    switch (propId) {
        case CAP_PROP_FRAME_WIDTH:
            width = static_cast<int>(value);
            rebuildBuffer_();
            return true;
        case CAP_PROP_FRAME_HEIGHT:
            height = static_cast<int>(value);
            rebuildBuffer_();
            return true;
        case CAP_PROP_FPS:
            fps = std::max(1, static_cast<int>(value));
            return true;
        default:
            return false;
    }
}

// printInfo: Human-readable description of the current capture configuration.
void TestPatternCapture::printInfo() const {
    printf("[TestPattern] Resolution: %dx%d, Format: BGR888, FPS: %d\n",
           width, height, fps);
}

// getDeviceInfo: Return the identity of the virtual device at `index`.
// Only index 0 is valid; other indices return false.  The device name and an empty path
// are written into the output references on success.
bool TestPatternCapture::getDeviceInfo(int index, std::string& name, std::string& path) {
    if (index != 0) return false;
    name = "Test Pattern Generator (Color Bars)";
    path = "";
    return true;
}
