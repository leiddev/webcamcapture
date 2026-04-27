#include "rga_buffer.h"

#ifdef __linux__

#include "dma_alloc.h"
#include "im2d.hpp"

#include <iostream>

RgaBuffer::RgaBuffer() = default;

RgaBuffer::~RgaBuffer() {
    if (handle_) {
        releasebuffer_handle(handle_);
        handle_ = 0;
    }
    if (data_) {
        dma_buf_free(bufSize_, &dmaFd_, data_);
        reset();
    }
}

RgaBuffer::RgaBuffer(RgaBuffer&& other) noexcept
    : bufSize_(other.bufSize_),
      dmaFd_(other.dmaFd_),
      data_(other.data_),
      handle_(other.handle_) {
    other.reset();
}

RgaBuffer& RgaBuffer::operator=(RgaBuffer&& other) noexcept {
    if (this != &other) {
        this->~RgaBuffer();
        new (this) RgaBuffer(std::move(other));
    }
    return *this;
}

bool RgaBuffer::allocate(size_t size) {
    if (isAllocated()) return false;

    /*
     * Allocate dma_buf within 4G from dma32_heap,
     * return dma_fd and virtual address.
     */
    int ret = dma_buf_alloc(DMA_HEAP_DMA32_UNCACHED_PATH, size, &dmaFd_, &data_);
    if (ret < 0) {
        std::cerr << "RgaBuffer: dma_buf_alloc failed (" << ret << ")!" << std::endl;
        reset();
        return false;
    }
    bufSize_ = size;
    return true;
}

bool RgaBuffer::import() {
    if (!isAllocated() || isImported()) return false;

    /*
     * Import the allocated dma_fd into RGA by calling
     * importbuffer_fd, and use the returned buffer_handle
     * to call RGA to process the image.
     */
    handle_ = importbuffer_fd(dmaFd_, bufSize_);
    if (handle_ == 0) {
        std::cerr << "RgaBuffer: importbuffer_fd failed!" << std::endl;
        return false;
    }
    return true;
}

void RgaBuffer::releaseHandle() {
    if (handle_) {
        releasebuffer_handle(handle_);
        handle_ = 0;
    }
}

void RgaBuffer::reset() {
    bufSize_ = 0;
    dmaFd_   = 0;
    data_    = nullptr;
    handle_  = 0;
}

#endif  // __linux__
