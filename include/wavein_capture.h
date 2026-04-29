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

// Callback mode selection:
//   0 = CALLBACK_FUNCTION  - Uses a static callback function invoked by the system.
//                            The callback runs on a system-managed thread.  In this
//                            mode, if the audio device is removed or changed while
//                            capture is active, the system's callback thread can
//                            deadlock against the application's audio pipeline
//                            (e.g. holding a lock that the main thread also needs
//                            to teardown the device).  This is a known limitation
//                            of CALLBACK_FUNCTION in Windows MME.
//
//   1 = CALLBACK_THREAD   - Uses a dedicated application thread with its own message
//                            pump.  All MM_WIM_* messages are dispatched through
//                            GetMessage on the app-controlled thread, eliminating the
//                            deadlock risk described above.  Preferred for
//                            long-running capture sessions or when device hot-swap
//                            must be handled gracefully.
#define USE_THREAD_CALLBACK 1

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

    bool checkDeviceStatus() override;

private:
    static constexpr int NUM_BUFFERS = 8;

#if USE_THREAD_CALLBACK
    // CALLBACK_THREAD mode
    static DWORD WINAPI WaveInThreadStatic(LPVOID param);
    void WaveInThread();
#else
    // CALLBACK_FUNCTION mode
    static DWORD WINAPI WaveInCallbackStatic(HANDLE h, UINT msg, DWORD_PTR instance, DWORD_PTR p1, DWORD_PTR p2);
    DWORD WaveInCallback(HANDLE h, UINT msg, DWORD_PTR p1, DWORD_PTR p2);
#endif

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
    std::atomic<bool> isDeviceError_{ false };

#if USE_THREAD_CALLBACK
    // CALLBACK_THREAD mode members
    HANDLE thread_{nullptr};
    HANDLE readyEvent_{nullptr};
    DWORD threadId_{0};
#endif
};

#endif  // WAVEIN_CAPTURE_H
