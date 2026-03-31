/**
 * @file buffered_storage.cpp
 * @brief Buffered storage device implementation
 *
 * Implements a buffered wrapper around IStorageDevice to improve write
 * performance by reducing the number of actual I/O operations.
 *
 * = Two-Phase Write Model =
 *
 * This class operates in two mutually exclusive phases:
 *
 *   1. Body phase (default)
 *      All write data is accumulated in an internal byte buffer
 *      (buffer_, sized to batchSize_). When the buffer fills, it is
 *      flushed to disk via a single underlying_->write() call. This
 *      batches many small writes into fewer, larger I/O operations,
 *      dramatically reducing syscall overhead and disk seeks.
 *
 *   2. MOOV phase (opt-in, for MP4 finalization)
 *      After enterMoovPhase() is called, the body buffer is flushed to
 *      disk immediately, establishing a fixed moovStartPos_ (the end of
 *      the body). From this point on:
 *        - Body writes (targetPos < moovStartPos_) fall back to the body
 *          phase path, flushing MOOV data to disk first.
 *        - MOOV writes (targetPos >= moovStartPos_) are buffered in
 *          moovBuffer_ in memory and are NOT flushed until exitMoovPhase().
 *          This allows MP4 writers to make many small, scattered MOOV
 *          metadata updates in memory, then flush them all in a single
 *          sequential underlying_->write() call at the end.
 *
 *      read() is only safe to use on the body region during MOOV phase.
 *      Reading from the MOOV region returns -1 because MOOV data lives
 *      only in moovBuffer_ (not yet on disk).
 *
 *      SEEK_SET / SEEK_CUR / SEEK_END all work correctly within the
 *      MOOV region. Seeking into the body region while MOOV phase is
 *      active flushes all buffered MOOV data to disk before seeking.
 *
 *      flush() during MOOV phase flushes only the body buffer;
 *      moovBuffer_ is intentionally NOT flushed by flush() - only
 *      exitMoovPhase() writes it out.
 *
 *      truncate() during MOOV phase first flushes moovBuffer_ to disk
 *      before truncating. If the requested size falls inside the MOOV
 *      region, only the portion before that offset survives; the rest
 *      is silently discarded.
 *
 * = Thread Safety =
 *
 * All public methods are protected by a single std::mutex. The caller
 * does not need external synchronization.
 *
 * = Performance Characteristics =
 *
 *   Body phase:   O(1) amortized per write; one underlying write per
 *                 batchSize_ bytes.
 *   MOOV phase:   O(1) per write (in-memory memcpy); one underlying write
 *                 total for all MOOV data at exitMoovPhase().
 *
 * Usage example:
 *     auto dev = std::make_unique<BufferedStorageDevice>(512 * 1024);
 *     dev->open("video.mp4", true, true);
 *
 *     // Normal body writes (video samples) - batched I/O
 *     dev->write(sampleData.data(), sampleData.size());
 *
 *     // Switch to MOOV phase for finalization
 *     dev->enterMoovPhase();
 *     // Many small MOOV metadata writes - all buffered in memory
 *     dev->write(moovChunk1.data(), moovChunk1.size());
 *     dev->write(moovChunk2.data(), moovChunk2.size());
 *     // ... many more small chunks ...
 *     dev->exitMoovPhase();  // single sequential write for all MOOV data
 *
 *     dev->close();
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

/**
 * Closes the device. If called while MOOV phase is still active (i.e.
 * enterMoovPhase() was called but exitMoovPhase() was not), the buffered
 * MOOV data is silently discarded. All remaining body data is flushed.
 */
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

/**
 * Reads data from the underlying storage.
 *
 * During MOOV phase:
 *   - Body region (pos < moovStartPos_): seeks underlying to pos and reads.
 *     Advances moovVirtualPos_ and underlyingPos_ by the number of bytes
 *     actually read.
 *   - MOOV region (pos >= moovStartPos_): returns -1 because MOOV data
 *     lives only in moovBuffer_ and has not been written to disk yet.
 * Outside MOOV phase: delegates directly to underlying_->read().
 */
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

/**
 * Writes data to the storage.
 *
 * During MOOV phase:
 *   - If targetPos >= moovStartPos_: appends to moovBuffer_ in memory.
 *     Grows moovBuffer_ if needed (amortized O(1)). Updates moovWritePos_
 *     and moovBuffered_. moovBuffer_ is NOT flushed until exitMoovPhase().
 *   - If targetPos < moovStartPos_ (body region): flushes moovBuffer_ to
 *     disk first, then falls through to the body-phase batch path.
 *
 * Outside MOOV phase (body phase): normal batch buffering. When buffer_
 * fills it is flushed; when buffered_ reaches batchSize_ it is flushed
 * eagerly to prevent unbounded memory growth.
 */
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

/**
 * Moves the read/write cursor.
 *
 * MOOV-phase behavior depends on where the target lands:
 *   - Within MOOV region (targetPos >= moovStartPos_): moves the virtual
 *     cursor within moovBuffer_ without touching disk.
 *   - Within body region (targetPos < moovStartPos_): flushes moovBuffer_
 *     to disk in one sequential write, then clears MOOV state and falls
 *     through to a body-phase seek.
 *
 * SEEK_SET / SEEK_CUR / SEEK_END are all supported. After MOOV data is
 * flushed, relative offsets (SEEK_CUR / SEEK_END) are adjusted to account
 * for the bytes already written so the final seek lands at the correct
 * file position.
 */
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

/**
 * Returns the current file position.
 *
 * During MOOV phase: returns moovStartPos_ + moovBuffered_, i.e. the
 * highest written byte offset within the MOOV region (one past the last
 * valid MOOV byte). This represents the logical end of the virtual file.
 * Outside MOOV phase: returns underlyingPos_.
 */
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

/**
 * Forces all buffered data to disk.
 *
 * During MOOV phase: flushes only the body buffer (buffer_). The moovBuffer_
 * is intentionally NOT flushed here - it is only written out when exitMoovPhase()
 * is called. This is critical because flush() may be called during recording
 * to persist body data without finalizing the MOOV region.
 * Outside MOOV phase: flushes buffer_ as normal.
 */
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

/**
 * Returns the current logical file size.
 *
 * During MOOV phase: returns moovStartPos_ + moovBuffered_, reflecting
 * both flushed body bytes and buffered (unflushed) MOOV bytes.
 * Outside MOOV phase: returns the size of the underlying file plus any
 * bytes still held in buffer_.
 */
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

/**
 * Truncates the file to the given size.
 *
 * During MOOV phase: moovBuffer_ is flushed to disk first (so its content
 * is not lost by the truncate), then the underlying device truncates the file
 * at size. If size falls inside the MOOV region, only the portion of MOOV
 * data before size survives; the rest is silently discarded by truncate.
 * Outside MOOV phase: flushes body buffer and delegates to underlying_.
 */
bool BufferedStorageDevice::truncate(int64_t size) {
    if (!isOpen_.load(std::memory_order_acquire) || !underlying_) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);

    if (buffered_ > 0) {
        flushInternalNoLock();
    }

    // In MOOV phase, flush moov data to disk before truncating.
    // If size falls inside the MOOV region, data beyond size is lost.
    if (moovInProgress_) {
        // Flush moov data so it is not lost by truncate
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

/**
 * Enters MOOV phase. Must be called after all body data has been written
 * and before any MOOV metadata writes begin.
 *
 * This call:
 *   1. Flushes any remaining body buffer to disk (ensures moovStartPos_
 *      reflects the true end of the body).
 *   2. Captures underlyingPos_ as moovStartPos_.
 *   3. Resets all MOOV state variables (moovWritePos_, moovVirtualPos_,
 *      moovBuffered_, moovBuffer_).
 *   4. Sets moovInProgress_ = true.
 *
 * Idempotent: if already in MOOV phase, this is a no-op (returns immediately).
 * After this call, all write() calls targeting moovStartPos_ or beyond will
 * be buffered in moovBuffer_ rather than flushed immediately. Seeking into
 * the body region will flush moovBuffer_ first.
 */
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

/**
 * Exits MOOV phase and writes all buffered MOOV data to disk.
 *
 * This call:
 *   1. Seeks the underlying device to moovStartPos_.
 *   2. Writes the entire moovBuffer_ in a single sequential operation.
 *   3. Clears all MOOV state (moovInProgress_ = false, etc.).
 *
 * If moovBuffered_ is zero (no MOOV data was written), this is a no-op.
 * If called while not in MOOV phase, also a no-op (guarded by moovInProgress_).
 *
 * After this call the device returns to body phase; normal buffered writes
 * and read() operations on the full file (including the MOOV region now on
 * disk) resume as usual.
 */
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
