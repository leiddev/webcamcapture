#ifndef TEST_PATTERN_CAPTURE_H
#define TEST_PATTERN_CAPTURE_H

#include "webcam_interface.h"
#include <thread>
#include <chrono>
#include <vector>
#include <array>

class TestPatternCapture : public WebcamCaptureImpl {
public:
    explicit TestPatternCapture(const WebcamConfig& config = WebcamConfig());
    ~TestPatternCapture() override;

    bool open() override;
    bool isOpened() const override { return opened_; }
    void release() override { opened_ = false; }

    bool read(WebcamFrame& frame) override;
    bool grab() override;
    bool retrieve(WebcamFrame& frame) override;

    double get(int propId) const override;
    bool set(int propId, double value) override;

    void printInfo() const override;

    static int getDeviceCount() { return 1; }
    static bool getDeviceInfo(int index, std::string& name, std::string& path);

private:
    void rebuildBuffer_();

    bool opened_ = false;
    bool firstFrame_ = true;
    std::chrono::steady_clock::time_point lastFrameTime_;

    std::vector<uint8_t> buffer_;
    WebcamFrame currentFrame_;

    int cachedWidth_ = 0;
    int cachedHeight_ = 0;

    static constexpr std::array<std::array<uint8_t, 3>, 8> kColors = {{
        {255, 255, 255},  // White
        {255, 255,   0},  // Yellow
        {  0, 255, 255},  // Cyan
        {  0, 255,   0},  // Green
        {255,   0, 255},  // Magenta
        {255,   0,   0},  // Red
        {  0,   0, 255},  // Blue
        {  0,   0,   0}   // Black
    }};
};

#endif
