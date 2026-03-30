/**
 * @file buffered_storage.cpp
 * @brief Buffered storage device implementation
 *
 * Implements a buffered wrapper around IStorageDevice to improve write
 * performance by reducing the number of actual I/O operations.
 *
 * Key concepts:
 * - Write buffering: Accumulates data in an internal buffer before flushing
 * - Batch writes: Groups multiple small writes into larger, more efficient I/O
 * - Automatic flush: Ensures all buffered data is written on close or flush()
 * - Thread-safe: Uses mutex to protect buffer operations
 *
 * Performance benefits:
 * - Reduces system call overhead by batching writes
 * - Minimizes disk seek operations
 * - Default batch size: 512KB (suitable for video recording)
 *
 * Usage example:
 *     auto device = std::make_unique<BufferedStorageDevice>(512 * 1024);
 *     device->open("video.ts", true);
 *     // Multiple small writes are buffered and batched
 *     device->close();  // Flushes remaining buffer automatically
 */

#include "buffered_storage.h"

#include <algorithm>
#include <cstring>

BufferedStorageDevice::BufferedStorageDevice(size_t batchSize)
    : batchSize_(batchSize), buffer_(batchSize) {
}

BufferedStorageDevice::~BufferedStorageDevice() {
    if (isOpen_.load(std::memory_order_acquire)) {
        close();
    }
}

bool BufferedStorageDevice::open(const char* path, bool forWrite, bool forRead) {
    if (isOpen_.load(std::memory_order_acquire)) {
        return false;
    }

    underlying_ = IStorageDevice::create(path);
    if (!underlying_ || !underlying_->open(path, forWrite, forRead)) {
        underlying_.reset();
        return false;
    }

    isOpen_.store(true, std::memory_order_release);
    return true;
}

bool BufferedStorageDevice::close() {
    if (!isOpen_.load(std::memory_order_acquire)) {
        return true;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        // If moov phase was not properly exited, discard moov data
        if (moovInProgress_) {
            moovBuffer_.clear();
            moovBuffered_ = 0;
            moovWritePos_ = 0;
            moovInProgress_ = false;
        }
        flushInternalNoLock();
    }

    bool ok = underlying_->close();
    underlying_.reset();
    isOpen_.store(false, std::memory_order_release);
    return ok;
}

int64_t BufferedStorageDevice::read(void* buf, int64_t size) {
    if (!isOpen_.load(std::memory_order_acquire) || !underlying_) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(mutex_);

    if (moovInProgress_) {
        int64_t pos = moovVirtualPos_;
        if (pos < moovStartPos_) {
            // read body region: seek + read, then advance virtual position
            underlying_->seek(pos, SEEK_SET);
            int64_t n = underlying_->read(buf, size);
            if (n > 0) {
                moovVirtualPos_ += n;
                underlyingPos_ += n;
            }
            return n;
        } else {
            // read MOOV region: data is in moovBuffer_, return -1
            return -1;
        }
    }

    return underlying_->read(buf, size);
}

int64_t BufferedStorageDevice::write(const void* buf, int64_t size) {
    if (!isOpen_.load(std::memory_order_acquire) || !underlying_) {
        return -1;
    }

    if (size <= 0) {
        return 0;
    }

    std::lock_guard<std::mutex> lock(mutex_);

    // MOOV phase: write into memory buffer
    if (moovInProgress_) {
        int64_t targetPos = moovVirtualPos_;
        if (targetPos >= moovStartPos_) {
            int64_t offsetInMoov = targetPos - moovStartPos_;
            size_t needed = static_cast<size_t>(offsetInMoov) + static_cast<size_t>(size);
            if (moovBuffer_.size() < needed) {
                moovBuffer_.resize(needed);
            }
            std::memcpy(moovBuffer_.data() + offsetInMoov, buf, size);
            moovWritePos_ += size;
            moovBuffered_ = std::max(moovBuffered_,
                static_cast<size_t>(moovWritePos_ - moovStartPos_));
            moovVirtualPos_ = moovWritePos_;
            return size;
        }
        // Target is in body region: flush moov state and fall through
    }

    // Body phase: normal batch buffering
    const uint8_t* src = static_cast<const uint8_t*>(buf);
    int64_t remaining = size;

    while (remaining > 0) {
        // Flush buffer if it is full
        if (buffered_ == buffer_.size()) {
            if (!flushInternalNoLock()) {
                return (size - remaining) > 0 ? (size - remaining) : -1;
            }
        }

        size_t spaceInBuf = buffer_.size() - buffered_;
        size_t toCopy = static_cast<size_t>(std::min<int64_t>(remaining, static_cast<int64_t>(spaceInBuf)));

        std::memcpy(buffer_.data() + buffered_, src, toCopy);
        src += toCopy;
        buffered_ += toCopy;
        remaining -= toCopy;
    }

    // If buffered amount reaches the batch threshold, flush immediately.
    if (buffered_ >= batchSize_) {
        if (!flushInternalNoLock()) {
            return (size - remaining) > 0 ? (size - remaining) : -1;
        }
    }

    return size;
}

int64_t BufferedStorageDevice::seek(int64_t offset, int whence) {
    if (!isOpen_.load(std::memory_order_acquire) || !underlying_) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(mutex_);

    if (buffered_ > 0) {
        flushInternalNoLock();
    }

    if (moovInProgress_) {
        int64_t targetPos;
        if (whence == SEEK_SET) {
            targetPos = offset;
        } else if (whence == SEEK_CUR) {
            targetPos = moovVirtualPos_ + offset;
        } else if (whence == SEEK_END) {
            targetPos = moovStartPos_ + static_cast<int64_t>(moovBuffered_) + offset;
        } else {
            return -1;
        }

        if (targetPos >= moovStartPos_) {
            moovWritePos_ = targetPos;
            moovVirtualPos_ = targetPos;
            return targetPos;
        }

        // Target is in body region: flush MOOV data to disk first,
        // then fall through to body seek.
        if (moovBuffered_ > 0) {
            underlying_->seek(moovStartPos_, SEEK_SET);
            int64_t written = underlying_->write(moovBuffer_.data(), static_cast<int64_t>(moovBuffered_));
            if (written > 0) {
                if ((whence == SEEK_CUR) || (whence == SEEK_END)) {
                    offset = offset - written;
                }
            }
        }
        moovBuffer_.clear();
        moovBuffered_ = 0;
        moovWritePos_ = 0;
        moovVirtualPos_ = targetPos;
    }

    int64_t result = underlying_->seek(offset, whence);
    if (result >= 0) {
        underlyingPos_ = result;
    }
    return result;
}

int64_t BufferedStorageDevice::tell() const {
    if (!isOpen_.load(std::memory_order_acquire) || !underlying_) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (moovInProgress_) {
        return moovStartPos_ + static_cast<int64_t>(moovBuffered_);
    }
    return underlyingPos_;
}

bool BufferedStorageDevice::flush() {
    if (!isOpen_.load(std::memory_order_acquire) || !underlying_) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    // In MOOV phase, flush only the body buffer (moovBuffer_ is flushed by exitMoovPhase).
    if (moovInProgress_) {
        if (buffered_ > 0) {
            flushInternalNoLock();
        }
        return underlying_->flush();
    }
    if (!flushInternalNoLock()) {
        return false;
    }
    return underlying_->flush();
}

int64_t BufferedStorageDevice::size() const {
    if (!isOpen_.load(std::memory_order_acquire) || !underlying_) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (moovInProgress_) {
        return moovStartPos_ + static_cast<int64_t>(moovBuffered_);
    }
    // Include buffered bytes that haven't been flushed yet
    return std::max(underlyingPos_, underlying_->size()) + static_cast<int64_t>(buffered_);
}

bool BufferedStorageDevice::truncate(int64_t size) {
    if (!isOpen_.load(std::memory_order_acquire) || !underlying_) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);

    if (buffered_ > 0) {
        flushInternalNoLock();
    }

    // In MOOV phase, flush moov data before truncating the body region.
    // Truncating into the MOOV region is not supported.
    if (moovInProgress_) {
        // Force moov data to disk first so it is not lost by truncate
        if (moovBuffered_ > 0) {
            underlying_->seek(moovStartPos_, SEEK_SET);
            underlying_->write(moovBuffer_.data(), static_cast<int64_t>(moovBuffered_));
        }
        moovInProgress_ = false;
        moovBuffer_.clear();
        moovBuffered_ = 0;
        moovWritePos_ = 0;
    }

    bool ok = underlying_->truncate(size);
    if (ok) {
        underlyingPos_ = std::min(underlyingPos_, size);
    }
    return ok;
}

bool BufferedStorageDevice::flushInternalNoLock() {
    // MOOV phase: body writes are complete (enterMoovPhase flushed them),
    // only the body buffer remains. moovBuffer_ is NOT flushed here;
    // it is written out in exitMoovPhase().
    if (buffered_ == 0) {
        return true;
    }

    int64_t written = underlying_->write(buffer_.data(), static_cast<int64_t>(buffered_));
    if (written > 0) {
        underlyingPos_ += written;
    }
    buffered_ = 0;

    if (written < 0) {
        return false;
    }
    return true;
}

void BufferedStorageDevice::enterMoovPhase() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (moovInProgress_) {
        return;  // already in MOOV phase, no-op
    }
    // Flush any remaining body buffer first, then derive moovStartPos_ from actual disk position
    if (buffered_ > 0) {
        flushInternalNoLock();
    }

    moovStartPos_ = underlyingPos_;
    moovWritePos_ = underlyingPos_;
    moovVirtualPos_ = underlyingPos_;
    moovBuffered_ = 0;
    moovBuffer_.clear();
    moovInProgress_ = true;
}

void BufferedStorageDevice::exitMoovPhase() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!moovInProgress_) {
        return;
    }

    if (moovBuffered_ > 0) {
        // Write the entire MOOV block in one sequential operation
        underlying_->seek(moovStartPos_, SEEK_SET);
        underlying_->write(moovBuffer_.data(), static_cast<int64_t>(moovBuffered_));
    }

    moovInProgress_ = false;
    moovBuffer_.clear();
    moovBuffered_ = 0;
    moovWritePos_ = 0;
}
