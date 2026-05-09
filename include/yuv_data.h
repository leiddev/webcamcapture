// YuvData: RAII container for YUV frame data with vector storage and move semantics
// Owns YUV pixel data buffer (std::vector), supports deep copy and move operations
#ifndef YUV_DATA_H
#define YUV_DATA_H

#include <vector>
#include <cstdint>
#include <cstring>

struct YuvData {
    std::vector<uint8_t> data;
    int64_t timestampUs = 0;  // capture timestamp in microseconds
    int width = 0;
    int height = 0;
    uint8_t *yPlane = nullptr;
    uint8_t *uPlane = nullptr;
    uint8_t *vPlane = nullptr;

    YuvData() : timestampUs(0) {}

    // Construct from raw buffer (allocates and copies data)
    YuvData(const uint8_t* new_data, size_t size, int64_t timestamp, int width = 0, int height = 0)
        : timestampUs(timestamp), width(width), height(height) {
        if (size > 0 && new_data != nullptr) {
            data.assign(new_data, new_data + size);
            yPlane = data.data();
            uPlane = yPlane + width * height;
            vPlane = uPlane + width * height / 4;
        }
    }

    // Construct with move semantics for data
    YuvData(std::vector<uint8_t> new_data, int64_t timestamp, int width = 0, int height = 0)
        : data(std::move(new_data)), timestampUs(timestamp), width(width), height(height) {
        yPlane = data.data();
        uPlane = yPlane + width * height;
        vPlane = uPlane + width * height / 4;
    }

    // Copy constructor - deep copy
    YuvData(const YuvData& other)
        : data(other.data), timestampUs(other.timestampUs), width(other.width), height(other.height) {
        yPlane = data.data();
        uPlane = yPlane + width * height;
        vPlane = uPlane + width * height / 4;
    }

    // Move constructor
    YuvData(YuvData&& other) noexcept
        : data(std::move(other.data)), timestampUs(other.timestampUs), width(other.width), height(other.height) {
        other.timestampUs = 0;
        other.width = 0;
        other.height = 0;
        yPlane = data.data();
        other.yPlane = nullptr;
        uPlane = yPlane + width * height;
        other.uPlane = nullptr;
        vPlane = uPlane + width * height / 4;
        other.vPlane = nullptr;
    }

    // Copy assignment operator
    YuvData& operator=(const YuvData& other) {
        if (this != &other) {
            data = other.data;
            timestampUs = other.timestampUs;
            width = other.width;
            height = other.height;
            yPlane = data.data();
            uPlane = yPlane + width * height;
            vPlane = uPlane + width * height / 4;
        }
        return *this;
    }

    // Move assignment operator
    YuvData& operator=(YuvData&& other) noexcept {
        if (this != &other) {
            data = std::move(other.data);
            timestampUs = other.timestampUs;
            other.timestampUs = 0;
            width = other.width;
            other.width = 0;
            height = other.height;
            other.height = 0;
            yPlane = data.data();
            other.yPlane = nullptr;
            uPlane = yPlane + width * height;
            other.uPlane = nullptr;
            vPlane = uPlane + width * height / 4;
            other.vPlane = nullptr;
        }
        return *this;
    }

    // Destructor - default destructor handles vector cleanup
    ~YuvData() = default;

    // empty: Check if data is uninitialized or zero-sized
    bool empty() const { return data.empty(); }

    // size: Return the size of YUV data buffer
    size_t size() const { return data.size(); }

    // release: Clear data and reset timestamp
    void release() {
        data.clear();
        data.shrink_to_fit();
        timestampUs = 0;
        yPlane = nullptr;
        uPlane = nullptr;
        vPlane = nullptr;
    }

    // data_ptr: Get pointer to underlying data buffer
    uint8_t* data_ptr() { return data.data(); }
    const uint8_t* data_ptr() const { return data.data(); }
};

#endif // YUV_DATA_H
