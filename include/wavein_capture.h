// Windows WaveIn audio capture implementation header
#ifndef WAVEIN_CAPTURE_H
#define WAVEIN_CAPTURE_H

#include <string>
#include <vector>
#include <chrono>
#include <atomic>
#include <memory>
#include "audio_capture_interface.h"
#include "frame_queue.h"
#include <windows.h>
#include <mmsystem.h>

class WaveInCapture : public AudioCaptureImpl {
public:
    explicit WaveInCapture(int deviceIndex = -1);

    ~WaveInCapture() override;

    bool open(int deviceIndex = -1) override;
    void close() override;
    bool read(AudioFrame& frame) override;
    bool isOpened() const override;

    bool setSampleRate(int sampleRate) override;
    bool setChannels(int channels) override;

    static int getDeviceCount();
    static bool getDeviceInfo(int index, std::string& name, std::string& path);

private:
    static constexpr int NUM_BUFFERS = 8;

    static DWORD WINAPI WaveInCallbackStatic(HANDLE h, UINT msg, DWORD_PTR instance, DWORD_PTR p1, DWORD_PTR p2);
    DWORD WaveInCallback(HANDLE h, UINT msg, DWORD_PTR p1, DWORD_PTR p2);

    HWAVEIN hwi_;
    WAVEFORMATEX waveFmt_;
    int sampleRate_;
    int channels_;
    int frameSize_;
    std::vector<int16_t*> buffers_;
    std::vector<WAVEHDR> headers_;
    std::chrono::steady_clock::time_point startTimestamp_;

    std::unique_ptr<FrameQueue<AudioFrame>> frameQueue_;
    std::atomic<bool> running_{false};

#define WM_USER_WIM_DATA (WM_USER + 100)
};

#endif  // WAVEIN_CAPTURE_H
