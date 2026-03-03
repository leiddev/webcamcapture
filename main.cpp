#include <iostream>
#include <string>
#include <chrono>
#include <thread>
#include <cstring>
#include <ctime>
#include <cstdint>
#include <x264.h>
#ifdef PLATFORM_WINDOWS
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "include/webcam_interface.h"
#include "include/jpeg_helper.h"

std::string generateTimestamp() {
    auto now = std::chrono::system_clock::now();
    auto time_t_now = std::chrono::system_clock::to_time_t(now);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()) % 1000;

    std::tm* tm_info = localtime(&time_t_now);
    char buffer[32];
    strftime(buffer, sizeof(buffer), "%Y%m%d_%H%M%S", tm_info);

    return std::string(buffer) + "_" + std::to_string(ms.count());
}

bool saveAsJpeg(const WebcamFrame& frame, const std::string& filename, int quality = 95) {
    if (frame.empty() || frame.data == nullptr) {
        std::cerr << "Error: Empty frame" << std::endl;
        return false;
    }

    if (frame.isJpeg && frame.jpegSize > 0) {
        FILE* f = fopen(filename.c_str(), "wb");
        if (!f) {
            std::cerr << "Error: Cannot open file " << filename << std::endl;
            return false;
        }
        size_t written = fwrite(frame.data, 1, frame.jpegSize, f);
        fclose(f);
        
        if (written == (size_t)frame.jpegSize) {
            std::cout << "Saved (raw JPEG): " << filename << std::endl;
            return true;
        } else {
            std::cerr << "Error: Failed to write JPEG data" << std::endl;
            return false;
        }
    } else {
        JpegWriter writer(quality);
        bool result = writer.save(frame.data, frame.width, frame.height, filename.c_str());
        if (result) {
            std::cout << "Saved: " << filename << std::endl;
        }
        return result;
    }
}

void sleep_ms(int milliseconds) {
#ifdef PLATFORM_WINDOWS
    Sleep(milliseconds);
#else
    usleep(milliseconds * 1000);
#endif
}

int main() {
    std::cout << "=== Webcam Capture Program ===" << std::endl;

#ifdef PLATFORM_WINDOWS
    std::cout << "Platform: Windows (VFW)" << std::endl;
#else
    std::cout << "Platform: Linux (V4L2)" << std::endl;
#endif

    std::cout << "Available devices: " << WebcamCapture::getDeviceCount() << std::endl;

    std::string deviceName, devicePath;
    if (WebcamCapture::getDeviceInfo(0, deviceName, devicePath)) {
        std::cout << "Using device: " << deviceName << std::endl;
    }

    std::cout << "Initializing camera..." << std::endl;

    WebcamCapture webcam(0, 1280, 720);

    if (!webcam.isOpened()) {
        std::cerr << "Error: Cannot open camera!" << std::endl;
        return -1;
    }

    webcam.printInfo();

    std::cout << "\nStarting capture..." << std::endl;
    std::cout << "Press 's' to save snapshot, 'q' to quit" << std::endl;

    int frameCount = 0;
    const int saveInterval = 30;

    while (true) {
        WebcamFrame frame = webcam.read();

        if (frame.empty()) {
            std::cerr << "Error: Failed to capture frame!" << std::endl;
            //break;
            continue;
        }

        frameCount++;

#ifdef PLATFORM_WINDOWS
        if (GetAsyncKeyState('S') & 0x8000) {
            std::string filename = "snapshot_" + generateTimestamp() + ".jpg";
            saveAsJpeg(frame, filename, 95);
            //sleep_ms(500);
        }
        if (GetAsyncKeyState('Q') & 0x8000) {
            std::cout << "Quitting..." << std::endl;
            break;
        }
#else
        std::cout << "\rFrame: " << frameCount << " (Press 's'+Enter to save, 'q'+Enter to quit) " << std::flush;
        char key = getchar();
        if (key == 's' || key == 'S') {
            std::string filename = "snapshot_" + generateTimestamp() + ".jpg";
            saveAsJpeg(frame, filename, 95);
        } else if (key == 'q' || key == 'Q') {
            std::cout << "\nQuitting..." << std::endl;
            break;
        }
#endif

        if (frameCount % saveInterval == 0) {
            std::string filename = "auto_capture_" + generateTimestamp() + ".jpg";
            saveAsJpeg(frame, filename, 90);
        }

        frame.release();
        sleep_ms(33);
    }

    return 0;
}
