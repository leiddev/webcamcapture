// YuvData: RAII container for YUV frame data with vector storage and move semantics
// Owns YUV pixel data buffer (std::vector), supports deep copy and move operations
#ifndef YUV_DATA_H
#define YUV_DATA_H

#include <vector>
#include <cstdint>
#include <cstring>

struct YuvData {
    std::vector<uint8_t> data;
    int64_t timestampUs;  // capture timestamp in microseconds

    YuvData() : timestampUs(0) {}

    // Construct from raw buffer (allocates and copies data)
    YuvData(const uint8_t* new_data, size_t size, int64_t timestamp)
        : timestampUs(timestamp) {
        if (size > 0 && new_data != nullptr) {
            data.assign(new_data, new_data + size);
        }
    }

    // Construct with move semantics for data
    YuvData(std::vector<uint8_t> new_data, int64_t timestamp)
        : data(std::move(new_data)), timestampUs(timestamp) {}

    // Copy constructor - deep copy
    YuvData(const YuvData& other)
        : data(other.data), timestampUs(other.timestampUs) {}

    // Move constructor
    YuvData(YuvData&& other) noexcept
        : data(std::move(other.data)), timestampUs(other.timestampUs) {
        other.timestampUs = 0;
    }

    // Copy assignment operator
    YuvData& operator=(const YuvData& other) {
        if (this != &other) {
            data = other.data;
            timestampUs = other.timestampUs;
        }
        return *this;
    }

    // Move assignment operator
    YuvData& operator=(YuvData&& other) noexcept {
        if (this != &other) {
            data = std::move(other.data);
            timestampUs = other.timestampUs;
            other.timestampUs = 0;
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
    }

    // data_ptr: Get pointer to underlying data buffer
    uint8_t* data_ptr() { return data.data(); }
    const uint8_t* data_ptr() const { return data.data(); }
};

#endif // YUV_DATA_H
