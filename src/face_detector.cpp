#include "face_detector.h"
#include "facedetectcnn.h"

#include <cstring>
#include <iostream>

#define DETECT_BUFFER_SIZE 0x9000

FaceDetector::FaceDetector() : detectBuffer_(nullptr), initialized_(false) {
}

FaceDetector::~FaceDetector() {
    release();
}

bool FaceDetector::init() {
    if (initialized_) {
        return true;
    }

    detectBuffer_ = (unsigned char*)malloc(DETECT_BUFFER_SIZE);
    if (!detectBuffer_) {
        std::cerr << "FaceDetector: Failed to allocate detection buffer" << std::endl;
        return false;
    }

    initialized_ = true;
    std::cout << "FaceDetector: Initialized" << std::endl;
    return true;
}

void FaceDetector::release() {
    if (detectBuffer_) {
        free(detectBuffer_);
        detectBuffer_ = nullptr;
    }
    initialized_ = false;
}

std::vector<FaceRectangle> FaceDetector::detect(const uint8_t* bgrData, int width, int height, int step) {
    std::vector<FaceRectangle> results;

    if (!initialized_ || !detectBuffer_) {
        return results;
    }

    int* pResults = facedetect_cnn(detectBuffer_, (unsigned char*)bgrData, width, height, step);

    if (!pResults) {
        return results;
    }

    int faceCount = *pResults;
    for (int i = 0; i < faceCount; i++) {
        short* p = ((short*)(pResults + 1)) + 16 * i;

        int confidence = p[0];
        int x = p[1];
        int y = p[2];
        int w = p[3];
        int h = p[4];

        if (confidence > 50) {
            FaceRectangle rect;
            rect.x = x;
            rect.y = y;
            rect.width = w;
            rect.height = h;
            rect.confidence = confidence / 100.0f;
            results.push_back(rect);
        }
    }

    return results;
}
