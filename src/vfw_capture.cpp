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
static uint8_t* g_frameBuffer = nullptr;
static long g_frameSize = 0;
static std::atomic<bool> g_newFrame{false};
static HWND g_capWnd = nullptr;
static bool g_isJpeg = false;
static long g_actualSize = 0;

static bool isJpegData(uint8_t* data, long size) {
    if (size < 2) return false;
    return data[0] == 0xFF && data[1] == 0xD8;
}

LRESULT CALLBACK FrameCallbackProc(HWND hWnd, LPVIDEOHDR lpVHdr) {
    if (lpVHdr && lpVHdr->lpData && lpVHdr->dwBytesUsed > 0) {
        g_isJpeg = isJpegData(lpVHdr->lpData, lpVHdr->dwBytesUsed);
        
        if (g_isJpeg) {
            g_actualSize = lpVHdr->dwBytesUsed;
        } else {
            g_actualSize = g_frameSize;
        }

        if (g_frameBuffer && g_frameSize >= g_actualSize) {
            memcpy(g_frameBuffer, lpVHdr->lpData, g_actualSize);
            g_newFrame = true;
        }
    }
    return TRUE;
}

VFWCapture::VFWCapture(int deviceIndex, int width, int height) 
    : WebcamCaptureImpl(width, height), hwnd(nullptr), isConnected(false) {
    InitCommonControls();
    open(deviceIndex);
}

VFWCapture::~VFWCapture() {
    release();
}

void VFWCapture::cleanup() {
    if (hwnd) {
        capSetCallbackOnFrame(hwnd, nullptr);
        capSetCallbackOnVideoStream(hwnd, nullptr);
        capCaptureStop(hwnd);
        DestroyWindow(hwnd);
        hwnd = nullptr;
    }

    if (g_frameBuffer) {
        delete[] g_frameBuffer;
        g_frameBuffer = nullptr;
    }
    g_frameSize = 0;
    g_newFrame = false;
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
    g_frameSize = width * height * 3;
    g_frameBuffer = new uint8_t[g_frameSize];
    memset(g_frameBuffer, 0, g_frameSize);

    capSetCallbackOnFrame(hwnd, FrameCallbackProc);

    CAPTUREPARMS cp;
    capCaptureGetSetup(hwnd, &cp, sizeof(CAPTUREPARMS));
    cp.fYield = TRUE;
    cp.dwRequestMicroSecPerFrame = 33333;
    cp.fCaptureAudio = FALSE;
    cp.wPercentDropForError = 100;
    capCaptureSetSetup(hwnd, &cp, sizeof(CAPTUREPARMS));

    BITMAPINFOHEADER bmih = {0};
    capGetVideoFormat(hwnd, &bmih, sizeof(BITMAPINFOHEADER));
    bmih.biSize = sizeof(BITMAPINFOHEADER);
    bmih.biWidth = width;
    bmih.biHeight = height;
    bmih.biPlanes = 1;
    bmih.biBitCount = 24;
    bmih.biCompression = MAKEFOURCC('M', 'J', 'P', 'G');
    capSetVideoFormat(hwnd, &bmih, sizeof(BITMAPINFOHEADER));

    capPreviewRate(hwnd, 30);
    capPreview(hwnd, TRUE);

    deviceName = "Camera " + std::to_string(deviceIndex);
    isConnected = true;
    return true;
}

bool VFWCapture::open(int deviceIndex) {
    release();
    return initCapture(deviceIndex);
}

void VFWCapture::release() {
    cleanup();
}

bool VFWCapture::grab() {
    if (!isConnected || !hwnd) {
        return false;
    }

    g_newFrame = false;
    return capGrabFrameNoStop(hwnd) != FALSE;
}

bool VFWCapture::retrieve(WebcamFrame& frame) {
    if (!g_newFrame || !g_frameBuffer) {
        return false;
    }

    frame.data = new uint8_t[g_actualSize];
    memcpy(frame.data, g_frameBuffer, g_actualSize);
    frame.width = width;
    frame.height = height;
    frame.channels = 3;
    frame.size = g_frameSize;
    frame.isJpeg = g_isJpeg;
    frame.jpegSize = g_actualSize;

    g_newFrame = false;
    return true;
}

bool VFWCapture::read(WebcamFrame& frame) {
    if (!isConnected) {
        return false;
    }

    if (!grab()) return false;

    for (int i = 0; i < 30; i++) {
        Sleep(10);
        if (g_newFrame) {
            break;
        }
    }

    return retrieve(frame);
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
