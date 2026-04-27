#ifndef RGA_BUFFER_H
#define RGA_BUFFER_H

#ifdef __linux__

#include "im2d_type.h"
#include <cstddef>
#include <cstdint>

class RgaBuffer {
public:
    RgaBuffer();
    ~RgaBuffer();

    RgaBuffer(RgaBuffer&& other) noexcept;
    RgaBuffer& operator=(RgaBuffer&& other) noexcept;
    RgaBuffer(const RgaBuffer&) = delete;
    RgaBuffer& operator=(const RgaBuffer&) = delete;

    bool allocate(size_t size);
    bool import();
    void releaseHandle();

    rga_buffer_handle_t handle() const { return handle_; }
    void* data() const { return data_; }
    int fd() const { return dmaFd_; }
    size_t size() const { return bufSize_; }
    bool isAllocated() const { return data_ != nullptr; }
    bool isImported() const { return handle_ != 0; }

private:
    void reset();

    size_t  bufSize_           = 0;
    int     dmaFd_              = 0;
    void*   data_               = nullptr;
    rga_buffer_handle_t handle_ = 0;
};

#endif  // __linux__
#endif  // RGA_BUFFER_H
