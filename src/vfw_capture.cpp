#ifdef _WIN32

// Windows VFW (Video for Windows) capture backend implementation
// Legacy capture API using capCreateCaptureWindow and message-based callbacks

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <vfw.h>
#include <commctrl.h>
#include <iostream>
#include <string>
#include <vector>
#include <memory>
#include <atomic>
#include <mutex>
#include <chrono>
#include "webcam_interface.h"
#include "vfw_capture.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "vfw32.lib")

// Global state for frame delivery
static std::mutex g_frameMutex;
static std::atomic<bool> g_captureRunning{false};
static std::atomic<bool> g_deviceError{false};
static HWND g_capWnd = nullptr;
static FrameQueue<WebcamFrame>* g_frameQueue = nullptr;
static std::chrono::steady_clock::time_point g_startTimestamp;

// Convert PixelFormat enum to VFW fourcc
static DWORD pixelFormatToFourcc(PixelFormat fmt) {
    switch (fmt) {
        case PixelFormat::MJPG: return MAKEFOURCC('M', 'J', 'P', 'G');
        case PixelFormat::YUYV: return MAKEFOURCC('Y', 'U', 'Y', 'V');
        case PixelFormat::NV12: return MAKEFOURCC('N', 'V', '1', '2');
        case PixelFormat::NV21: return MAKEFOURCC('N', 'V', '2', '1');
        case PixelFormat::H264: return MAKEFOURCC('H', '2', '6', '4');
        case PixelFormat::I420: return MAKEFOURCC('I', '4', '2', '0');
        default: return 0;
    }
}

// Convert VFW fourcc to PixelFormat enum
static PixelFormat fourccToPixelFormat(DWORD fourcc) {
    if (fourcc == MAKEFOURCC('M', 'J', 'P', 'G')) return PixelFormat::MJPG;
    if (fourcc == MAKEFOURCC('Y', 'U', 'Y', 'V')) return PixelFormat::YUYV;
    if (fourcc == MAKEFOURCC('N', 'V', '1', '2')) return PixelFormat::NV12;
    if (fourcc == MAKEFOURCC('N', 'V', '2', '1')) return PixelFormat::NV21;
    if (fourcc == MAKEFOURCC('H', '2', '6', '4')) return PixelFormat::H264;
    if (fourcc == MAKEFOURCC('I', '4', '2', '0')) return PixelFormat::I420;
    return PixelFormat::UNKNOWN;
}

// Convert PixelFormat enum to human-readable string
static const char* pixelFormatToString(PixelFormat fmt) {
    switch (fmt) {
        case PixelFormat::MJPG: return "MJPG";
        case PixelFormat::YUYV: return "YUYV";
        case PixelFormat::NV12: return "NV12";
        case PixelFormat::NV21: return "NV21";
        case PixelFormat::H264: return "H264";
        case PixelFormat::I420: return "I420";
        default: return "UNKNOWN";
    }
}

// Check if data buffer contains JPEG magic bytes (FF D8)
static bool isJpegData(uint8_t* data, long size) {
    if (size < 2) return false;
    return data[0] == 0xFF && data[1] == 0xD8;
}

// ErrorCallbackProc: VFW error callback handler
LRESULT CALLBACK ErrorCallbackProc(HWND hWnd, int nErrID, LPSTR lpErrorText) {
    if (!g_capWnd) return FALSE;
    std::cerr << "VFW: Error " << nErrID << ": " << lpErrorText << std::endl;
    g_deviceError.store(true);
    return (LRESULT)TRUE;
}

// StatusCallbackProc: VFW status callback handler
LRESULT CALLBACK StatusCallbackProc(HWND hWnd, int nID, LPSTR lpStatusText) {
    if (!g_capWnd) return FALSE;
    std::cout << "VFW: Status " << nID << ": " << lpStatusText << std::endl;
    switch (nID) {
        case IDS_CAP_END:
        case IDS_CAP_STAT_CAP_FINI:
            if (g_captureRunning) {
                g_deviceError.store(true);
            }
            break;
        default:
            break;
    }
    return (LRESULT)TRUE;
}

// FrameCallbackProc: VFW frame callback handler
// Receives video frames and pushes to global frame queue
LRESULT CALLBACK FrameCallbackProc(HWND hWnd, LPVIDEOHDR lpVHdr) {
    if (lpVHdr && lpVHdr->lpData && lpVHdr->dwBytesUsed > 0) {
        std::lock_guard<std::mutex> lock(g_frameMutex);

        bool isJpeg = isJpegData(lpVHdr->lpData, lpVHdr->dwBytesUsed);
        long actualSize = lpVHdr->dwBytesUsed;

        // Capture monotonic timestamp using steady_clock
        auto currentTimestamp = std::chrono::steady_clock::now();
        auto timestampUs = std::chrono::duration_cast<std::chrono::microseconds>(currentTimestamp - g_startTimestamp);

        WebcamFrame frame(lpVHdr->lpData, actualSize, 0, 0, 3, timestampUs.count(), isJpeg);

        if (g_frameQueue) {
          g_frameQueue->tryPush(std::move(frame));
        }
        //std::cout << "VFW: Frame callback" << std::endl;
    }
    return TRUE;
}

// ---------------------------------------------------------------------------
// VFWCapture implementation
// ---------------------------------------------------------------------------

// Constructor: Initialize capture window, frame queue, and open device
VFWCapture::VFWCapture(const WebcamConfig& config)
    : WebcamCaptureImpl(config), hwnd(nullptr), isConnected(false) {
    frameQueue_ = std::make_unique<FrameQueue<WebcamFrame>>(10);
    InitCommonControls();
    open();
}

// Destructor: Release all resources
VFWCapture::~VFWCapture() {
    release();
}

// cleanup: Stop capture, unregister callbacks, and destroy capture window
void VFWCapture::cleanup() {
    g_captureRunning = false;
    g_frameQueue = nullptr;
    g_deviceError.store(false);
    
    if (hwnd) {
        capSetCallbackOnVideoStream(hwnd, nullptr);
        capCaptureStop(hwnd);
        DestroyWindow(hwnd);
        hwnd = nullptr;
    }

    g_capWnd = nullptr;
    isConnected = false;
}

// initCapture: Initialize VFW capture window and connect to capture driver
// Steps: register window class -> create capture window -> connect driver
//        -> set callbacks -> configure capture parameters
bool VFWCapture::initCapture() {
    char capWndClass[] = "CapVfwClass";
    WNDCLASSEX wc = {0};
    wc.cbSize = sizeof(WNDCLASSEX);
    wc.lpfnWndProc = DefWindowProc;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.lpszClassName = capWndClass;

    if (!RegisterClassEx(&wc)) {
        std::cerr << "Failed to register window class" << std::endl;
        return false;
    }

    hwnd = capCreateCaptureWindowA(
        "Capture",
        WS_CHILD,
        0, 0, width, height,
        GetDesktopWindow(),
        0
    );

    if (!hwnd) {
        std::cerr << "Failed to create capture window" << std::endl;
        return false;
    }

    if (!capDriverConnect(hwnd, deviceIndex)) {
        std::cerr << "Failed to connect to driver " << deviceIndex << std::endl;
        DestroyWindow(hwnd);
        hwnd = nullptr;
        return false;
    }

    capDriverGetCaps(hwnd, &driverCaps, sizeof(CAPDRIVERCAPS));
    capGetStatus(hwnd, &status, sizeof(CAPSTATUS));

    g_capWnd = hwnd;
    g_frameQueue = frameQueue_.get();

    capSetCallbackOnError(hwnd, ErrorCallbackProc);
    capSetCallbackOnStatus(hwnd, StatusCallbackProc);
    capSetCallbackOnVideoStream(hwnd, FrameCallbackProc);

    CAPTUREPARMS cp;
    capCaptureGetSetup(hwnd, &cp, sizeof(CAPTUREPARMS));
    cp.fYield = TRUE;
    cp.dwRequestMicroSecPerFrame = 1000000 / fps;
    cp.fCaptureAudio = FALSE;
    cp.wPercentDropForError = 100;
    cp.fAbortLeftMouse = FALSE;
    cp.fAbortRightMouse = FALSE;
    cp.wNumVideoRequested = 10;
    cp.wNumAudioRequested = 10;
    capCaptureSetSetup(hwnd, &cp, sizeof(CAPTUREPARMS));

    deviceName = "Camera " + std::to_string(deviceIndex);
    isConnected = true;

    if (!setFormat(pixelFormat)) {
        std::cerr << "VFW: Failed to set format " << pixelFormatToString(pixelFormat) << std::endl;
        isConnected = false;
        return false;
    }

    // Record the start time
    g_startTimestamp = std::chrono::steady_clock::now();

    return true;
}

// open: Reinitialize capture device with current settings
bool VFWCapture::open() {
    release();
    return initCapture();
}

// release: Stop capture and cleanup all resources
void VFWCapture::release() {
    stopCapture();
    cleanup();
}

// startCapture: Start continuous capture mode (capCaptureSequenceNoFile)
bool VFWCapture::startCapture() {
    if (!isConnected || !hwnd) {
        return false;
    }

    if (g_captureRunning) {
        return true;
    }

    if (capCaptureSequenceNoFile(hwnd)) {
        g_captureRunning = true;
        std::cout << "VFW: Continuous capture started" << std::endl;
        return true;
    }

    std::cerr << "VFW: Failed to start continuous capture" << std::endl;
    return false;
}

// stopCapture: Stop continuous capture
void VFWCapture::stopCapture() {
    if (hwnd && g_captureRunning) {
        capCaptureStop(hwnd);
        g_captureRunning = false;
        std::cout << "VFW: Continuous capture stopped" << std::endl;
    }
}

// grab: Ensure capture is running (used in open-read-retrieve pattern)
bool VFWCapture::grab() {
    if (!isConnected || !hwnd) {
        return false;
    }

    if (!g_captureRunning) {
        if (!startCapture()) {
            return false;
        }
    }

    return true;
}

// retrieve: Pop the next available frame from queue
bool VFWCapture::retrieve(WebcamFrame& frame) {
    if (!frameQueue_ || frameQueue_->isEmpty()) {
        return false;
    }

    if (frameQueue_->tryPop(frame)) {
        frame.width = width;
        frame.height = height;
        return true;
    }
    return false;
}

// checkDeviceStatus: Check for device disconnection or errors
// Checks the error callback flag.
// Returns false if device is lost or capture stopped unexpectedly.
bool VFWCapture::checkDeviceStatus() {
    if (!isConnected || !hwnd)
        return false;

    if (g_deviceError.load()) {
        std::cerr << "VFW: Device error detected" << std::endl;
        return false;
    }

    return true;
}

// setFormat: Set pixel format via BITMAPINFOHEADER and VFW fourcc
bool VFWCapture::setFormat(PixelFormat format) {
    if (!isConnected || !hwnd) {
        return false;
    }

    DWORD fourcc = pixelFormatToFourcc(format);
    if (fourcc == 0) {
        std::cerr << "VFW: Unsupported format" << std::endl;
        return false;
    }

    // Check if format is supported (YUYV is commonly supported by VFW)
    // MJPG, NV12, NV21, H264 are typically not supported through VFW
    if (format != PixelFormat::YUYV && format != PixelFormat::MJPG) {
        std::cerr << "VFW: Format " << pixelFormatToString(format)
                  << " may not be supported by VFW. Only YUYV and MJPG are commonly supported." << std::endl;
    }

    BITMAPINFOHEADER bmih = {0};
    capGetVideoFormat(hwnd, &bmih, sizeof(BITMAPINFOHEADER));

    bmih.biSize = sizeof(BITMAPINFOHEADER);
    bmih.biWidth = width;
    bmih.biHeight = height;
    bmih.biPlanes = 1;
    bmih.biBitCount = 24;
    bmih.biCompression = fourcc;

    if (!capSetVideoFormat(hwnd, &bmih, sizeof(BITMAPINFOHEADER))) {
        std::cerr << "VFW: Failed to set format " << pixelFormatToString(format) << std::endl;
        return false;
    }

    // Verify the format was set
    capGetVideoFormat(hwnd, &bmih, sizeof(BITMAPINFOHEADER));
    pixelFormat = fourccToPixelFormat(bmih.biCompression);

    std::cout << "VFW: Format set to " << pixelFormatToString(pixelFormat) << std::endl;
    return true;
}

// getSupportedFormats: Probe device for supported formats by testing fourcc values
std::vector<PixelFormat> VFWCapture::getSupportedFormats(int deviceIndex) {
    std::vector<PixelFormat> formats;

    WNDCLASSEX wc = {0};
    wc.cbSize = sizeof(WNDCLASSEX);
    wc.lpfnWndProc = DefWindowProc;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.lpszClassName = "TempCapClassFormats";

    if (!RegisterClassEx(&wc)) return formats;

    HWND tempWnd = capCreateCaptureWindowA("Temp", 0, 0, 0, 0, 0, GetDesktopWindow(), 0);

    if (!capDriverConnect(tempWnd, deviceIndex)) {
        DestroyWindow(tempWnd);
        UnregisterClass("TempCapClassFormats", GetModuleHandle(nullptr));
        return formats;
    }

    BITMAPINFOHEADER bmih = {0};
    capGetVideoFormat(tempWnd, &bmih, sizeof(BITMAPINFOHEADER));

    // Query common VFW formats
    DWORD testFourccs[] = {
        MAKEFOURCC('M', 'J', 'P', 'G'),
        MAKEFOURCC('Y', 'U', 'Y', 'V'),
        MAKEFOURCC('U', 'Y', 'V', 'Y'),
        MAKEFOURCC('I', '4', '2', '0'),
        MAKEFOURCC('N', 'V', '1', '2'),
        MAKEFOURCC('N', 'V', '2', '1'),
    };

    for (DWORD fourcc : testFourccs) {
        bmih.biCompression = fourcc;
        bmih.biSize = sizeof(BITMAPINFOHEADER);

        if (capSetVideoFormat(tempWnd, &bmih, sizeof(BITMAPINFOHEADER))) {
            capGetVideoFormat(tempWnd, &bmih, sizeof(BITMAPINFOHEADER));
            PixelFormat fmt = fourccToPixelFormat(bmih.biCompression);
            formats.push_back(fmt);
        }
    }

    capDriverDisconnect(tempWnd);
    DestroyWindow(tempWnd);
    UnregisterClass("TempCapClassFormats", GetModuleHandle(nullptr));

    return formats;
}

// read: Blocking read of single frame (with 200ms timeout)
bool VFWCapture::read(WebcamFrame& frame) {
    if (!isConnected) {
        return false;
    }

    if (!g_captureRunning) {
        if (!startCapture()) {
            return false;
        }
    }

    for (int i = 0; i < 20; i++) {
        if (retrieve(frame)) {
            return true;
        }
        Sleep(10);
    }
    return false;
}

// get: Get capture property value (width, height, fps, format)
double VFWCapture::get(int propId) const {
    switch (propId) {
        case CAP_PROP_FRAME_WIDTH: return width;
        case CAP_PROP_FRAME_HEIGHT: return height;
        case CAP_PROP_FPS: return fps;
        case CAP_PROP_FORMAT: return static_cast<double>(pixelFormat);
        default: return 0;
    }
}

// set: Set capture property value (width, height, format)
bool VFWCapture::set(int propId, double value) {
    if (!isConnected) return false;

    switch (propId) {
        case CAP_PROP_FRAME_WIDTH:
            width = (int)value;
            break;
        case CAP_PROP_FRAME_HEIGHT:
            height = (int)value;
            break;
        case CAP_PROP_FORMAT:
            return setFormat(static_cast<PixelFormat>((int)value));
        default:
            return false;
    }

    BITMAPINFOHEADER bmih = {0};
    capGetVideoFormat(hwnd, &bmih, sizeof(BITMAPINFOHEADER));
    bmih.biWidth = width;
    bmih.biHeight = height;

    return capSetVideoFormat(hwnd, &bmih, sizeof(BITMAPINFOHEADER)) != FALSE;
}

// printInfo: Print camera information to stdout
void VFWCapture::printInfo() const {
    std::cout << "VFW Camera Info:" << std::endl;
    std::cout << "  Device: " << deviceName << std::endl;
    std::cout << "  Resolution: " << width << "x" << height << std::endl;
    std::cout << "  Format: " << pixelFormatToString(pixelFormat) << std::endl;
    std::cout << "  FPS: " << fps << std::endl;
    std::cout << "  Supported formats:" << std::endl;
    std::vector<PixelFormat> formats = getSupportedFormats(deviceIndex);
    for (const auto& format : formats) {
        std::cout << "    " << pixelFormatToString(format) << std::endl;
    }
}

// getDeviceCount: Get total number of available VFW capture devices
int VFWCapture::getDeviceCount() {
    WNDCLASSEX wc = {0};
    wc.cbSize = sizeof(WNDCLASSEX);
    wc.lpfnWndProc = DefWindowProc;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.lpszClassName = "TempCapClass";

    if (!RegisterClassEx(&wc)) return 0;

    HWND tempWnd = capCreateCaptureWindowA("Temp", 0, 0, 0, 0, 0, GetDesktopWindow(), 0);
    int count = 0;

    for (int i = 0; i < 10; i++) {
        if (capDriverConnect(tempWnd, i)) {
            count++;
            capDriverDisconnect(tempWnd);
        }
    }

    DestroyWindow(tempWnd);
    UnregisterClass("TempCapClass", GetModuleHandle(nullptr));
    return count;
}

// getDeviceInfo: Get device name and path by index
bool VFWCapture::getDeviceInfo(int index, std::string& name, std::string& path) {
    WNDCLASSEX wc = {0};
    wc.cbSize = sizeof(WNDCLASSEX);
    wc.lpfnWndProc = DefWindowProc;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.lpszClassName = "TempCapClass2";

    if (!RegisterClassEx(&wc)) return false;

    HWND tempWnd = capCreateCaptureWindowA("Temp2", 0, 0, 0, 0, 0, GetDesktopWindow(), 0);
    bool found = false;

    for (int i = 0; i <= index; i++) {
        if (capDriverConnect(tempWnd, i)) {
            if (i == index) {
                name = "Camera " + std::to_string(i);
                path = "\\\\.\\" + std::to_string(i);
                found = true;
            }
            capDriverDisconnect(tempWnd);
        }
    }

    DestroyWindow(tempWnd);
    UnregisterClass("TempCapClass2", GetModuleHandle(nullptr));
    return found;
}

#endif // PLATFORM_WINDOWS
