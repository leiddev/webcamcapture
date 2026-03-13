#ifndef FACE_DETECTOR_H
#define FACE_DETECTOR_H

#include <vector>
#include <cstdint>

struct FaceRectangle {
    int x;
    int y;
    int width;
    int height;
    float confidence;
};

class FaceDetector {
public:
    FaceDetector();
    ~FaceDetector();

    bool init();
    void release();

    std::vector<FaceRectangle> detect(const uint8_t* bgrData, int width, int height, int step);

private:
    unsigned char* detectBuffer_;
    bool initialized_;
};

#endif // FACE_DETECTOR_H
