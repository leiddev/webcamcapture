#ifdef PLATFORM_WINDOWS

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vfw.h>
#include <commctrl.h>
#include <iostream>
#include <string>
#include <vector>
#include <memory>
#include <atomic>
#include <mutex>
#include "webcam_interface.h"
#include "vfw_capture.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "vfw32.lib")

static std::mutex g_frameMutex;
static std::atomic<bool> g_captureRunning{false};
static HWND g_capWnd = nullptr;
static FrameQueue<WebcamFrame>* g_frameQueue = nullptr;

static bool isJpegData(uint8_t* data, long size) {
    if (size < 2) return false;
    return data[0] == 0xFF && data[1] == 0xD8;
}

LRESULT CALLBACK ErrorCallbackProc(HWND hWnd, int nErrID, LPSTR lpErrorText) {
    if (!g_capWnd) return FALSE;
    std::cerr << "VFW: Error " << nErrID << ": " << lpErrorText << std::endl;
    return (LRESULT)TRUE;
}

LRESULT CALLBACK StatusCallbackProc(HWND hWnd, int nID, LPSTR lpStatusText) {
    if (!g_capWnd) return FALSE;
    std::cout << "VFW: Status " << nID << ": " << lpStatusText << std::endl;
    return (LRESULT)TRUE;
}

LRESULT CALLBACK FrameCallbackProc(HWND hWnd, LPVIDEOHDR lpVHdr) {
    if (lpVHdr && lpVHdr->lpData && lpVHdr->dwBytesUsed > 0) {
        std::lock_guard<std::mutex> lock(g_frameMutex);

        bool isJpeg = isJpegData(lpVHdr->lpData, lpVHdr->dwBytesUsed);
        long actualSize = lpVHdr->dwBytesUsed;

        WebcamFrame frame;
        frame.data = new uint8_t[actualSize];
        memcpy(frame.data, lpVHdr->lpData, actualSize);
        frame.width = 0;
        frame.height = 0;
        frame.channels = 3;
        frame.size = actualSize;
        frame.isJpeg = isJpeg;

        if (g_frameQueue) {
          g_frameQueue->tryPush(std::move(frame));
        }
        //std::cout << "VFW: Frame callback" << std::endl;
    }
    return TRUE;
}

VFWCapture::VFWCapture(int deviceIndex, int width, int height) 
    : WebcamCaptureImpl(width, height), hwnd(nullptr), isConnected(false) {
    frameQueue_ = std::make_unique<FrameQueue<WebcamFrame>>(10);
    InitCommonControls();
    open(deviceIndex);
}

VFWCapture::~VFWCapture() {
    release();
}

void VFWCapture::cleanup() {
    g_captureRunning = false;
    g_frameQueue = nullptr;
    
    if (hwnd) {
        capSetCallbackOnVideoStream(hwnd, nullptr);
        capCaptureStop(hwnd);
        DestroyWindow(hwnd);
        hwnd = nullptr;
    }

    g_capWnd = nullptr;
    isConnected = false;
}

bool VFWCapture::initCapture(int deviceIndex) {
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

    width = status.uiImageWidth;
    height = status.uiImageHeight;

    g_capWnd = hwnd;
    g_frameQueue = frameQueue_.get();

    capSetCallbackOnError(hwnd, ErrorCallbackProc);
    capSetCallbackOnStatus(hwnd, StatusCallbackProc);
    capSetCallbackOnVideoStream(hwnd, FrameCallbackProc);

    CAPTUREPARMS cp;
    capCaptureGetSetup(hwnd, &cp, sizeof(CAPTUREPARMS));
    cp.fYield = TRUE;
    cp.dwRequestMicroSecPerFrame = 1000000 / 30;
    cp.fCaptureAudio = FALSE;
    cp.wPercentDropForError = 100;
    cp.fAbortLeftMouse = FALSE;
    cp.fAbortRightMouse = FALSE;
    cp.wNumVideoRequested = 10;
    cp.wNumAudioRequested = 10;
    capCaptureSetSetup(hwnd, &cp, sizeof(CAPTUREPARMS));

    BITMAPINFOHEADER bmih = {0};
    capGetVideoFormat(hwnd, &bmih, sizeof(BITMAPINFOHEADER));
    
    // Use MJPEG if supported by camera, otherwise use default format
    if (bmih.biCompression == 0 || bmih.biCompression == MAKEFOURCC('M', 'J', 'P', 'G')) {
        bmih.biSize = sizeof(BITMAPINFOHEADER);
        bmih.biWidth = width;
        bmih.biHeight = height;
        bmih.biPlanes = 1;
        bmih.biBitCount = 24;
        bmih.biCompression = MAKEFOURCC('M', 'J', 'P', 'G');
        capSetVideoFormat(hwnd, &bmih, sizeof(BITMAPINFOHEADER));
    }

    // Get actual format setting
    capGetVideoFormat(hwnd, &bmih, sizeof(BITMAPINFOHEADER));
    std::cout << "VFW: Using format " << (bmih.biCompression == MAKEFOURCC('M', 'J', 'P', 'G') ? "MJPEG" : "RGB/YUV") << std::endl;

    deviceName = "Camera " + std::to_string(deviceIndex);
    isConnected = true;
    
    return true;
}

bool VFWCapture::open(int deviceIndex) {
    release();
    return initCapture(deviceIndex);
}

void VFWCapture::release() {
    stopCapture();
    cleanup();
}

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

void VFWCapture::stopCapture() {
    if (hwnd && g_captureRunning) {
        capCaptureStop(hwnd);
        g_captureRunning = false;
        std::cout << "VFW: Continuous capture stopped" << std::endl;
    }
}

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

double VFWCapture::get(int propId) const {
    switch (propId) {
        case CAP_PROP_FRAME_WIDTH: return width;
        case CAP_PROP_FRAME_HEIGHT: return height;
        case CAP_PROP_FPS: return 30;
        default: return 0;
    }
}

bool VFWCapture::set(int propId, double value) {
    if (!isConnected) return false;

    switch (propId) {
        case CAP_PROP_FRAME_WIDTH:
            width = (int)value;
            break;
        case CAP_PROP_FRAME_HEIGHT:
            height = (int)value;
            break;
        default:
            return false;
    }

    BITMAPINFOHEADER bmih = {0};
    capGetVideoFormat(hwnd, &bmih, sizeof(BITMAPINFOHEADER));
    bmih.biWidth = width;
    bmih.biHeight = height;

    return capSetVideoFormat(hwnd, &bmih, sizeof(BITMAPINFOHEADER)) != FALSE;
}

void VFWCapture::printInfo() const {
    std::cout << "VFW Camera Info:" << std::endl;
    std::cout << "  Device: " << deviceName << std::endl;
    std::cout << "  Resolution: " << width << "x" << height << std::endl;
    std::cout << "  Format: MJPG" << std::endl;
    std::cout << "  FPS: 30" << std::endl;
}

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
