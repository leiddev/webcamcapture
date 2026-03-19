// Thread-safe fixed-capacity queue for passing frames between threads
// Uses a ring buffer with condition variables for blocking pop/push.
// Template works with any copyable/movable type T (e.g. WebcamFrame).
#ifndef FRAME_QUEUE_H
#define FRAME_QUEUE_H

#include <vector>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <chrono>
#include <memory>

template<typename T>
class FrameQueue {
public:
    // FrameQueue: Construct with fixed capacity (pre-allocates buffer)
    explicit FrameQueue(size_t capacity = 5);
    ~FrameQueue();

    // Non-copyable, non-movable (owns buffer_)
    FrameQueue(const FrameQueue&) = delete;
    FrameQueue& operator=(const FrameQueue&) = delete;

    // push (blocking): Wait until space is available, then enqueue item
    bool push(T&& item);
    bool push(const T& item);

    // pop (blocking): Wait until item is available, then dequeue into item
    bool pop(T& item);

    // tryPush/tryPop: Non-blocking - return false immediately if queue
    // is full (push) or empty (pop) instead of waiting
    bool tryPush(T&& item);
    bool tryPop(T& item);

    // pop with timeout: Blocking pop that fails after timeoutMs milliseconds
    bool pop(T& item, int timeoutMs);

    bool isEmpty() const;
    bool isFull() const;
    size_t size() const;
    size_t capacity() const { return capacity_; }

    // clear: Reset read/write pointers and discard all queued items
    void clear();

    // setBlocking: Enable/disable blocking behavior for push/pop calls.
    // When disabled, push/pop behave like their try* counterparts.
    void setBlocking(bool blocking);
    bool isBlocking() const { return blocking_; }

private:
    // Ring buffer backing store (pre-allocated at construction)
    std::vector<T> buffer_;
    const size_t capacity_;

    size_t writePos_;   // Next slot to write into
    size_t readPos_;    // Next slot to read from
    size_t count_;      // Current number of items in queue

    mutable std::mutex mutex_;
    std::condition_variable cvNotEmpty_;  // Signaled when item is available
    std::condition_variable cvNotFull_;     // Signaled when space is available

    std::atomic<bool> running_;  // Set false on destruction to unblock waiters
    bool blocking_;
};

template<typename T>
FrameQueue<T>::FrameQueue(size_t capacity)
    : buffer_(capacity), capacity_(capacity)
    , writePos_(0), readPos_(0), count_(0)
    , running_(true), blocking_(true) {
}

template<typename T>
FrameQueue<T>::~FrameQueue() {
    running_ = false;
    cvNotEmpty_.notify_all();
    cvNotFull_.notify_all();
}

template<typename T>
bool FrameQueue<T>::push(T&& item) {
    std::unique_lock<std::mutex> lock(mutex_);

    if (blocking_) {
        cvNotFull_.wait(lock, [this]() {
            return count_ < capacity_ || !running_;
        });
    }

    if (count_ >= capacity_) {
        return false;
    }

    buffer_[writePos_] = std::move(item);
    writePos_ = (writePos_ + 1) % capacity_;
    ++count_;

    cvNotEmpty_.notify_one();
    return true;
}

template<typename T>
bool FrameQueue<T>::push(const T& item) {
    std::unique_lock<std::mutex> lock(mutex_);

    if (blocking_) {
        cvNotFull_.wait(lock, [this]() {
            return count_ < capacity_ || !running_;
        });
    }

    if (count_ >= capacity_) {
        return false;
    }

    buffer_[writePos_] = item;
    writePos_ = (writePos_ + 1) % capacity_;
    ++count_;

    cvNotEmpty_.notify_one();
    return true;
}

template<typename T>
bool FrameQueue<T>::pop(T& item) {
    std::unique_lock<std::mutex> lock(mutex_);

    if (blocking_) {
        cvNotEmpty_.wait(lock, [this]() {
            return count_ > 0 || !running_;
        });
    }

    if (count_ == 0) {
        return false;
    }

    item = std::move(buffer_[readPos_]);
    readPos_ = (readPos_ + 1) % capacity_;
    --count_;

    cvNotFull_.notify_one();
    return true;
}

template<typename T>
bool FrameQueue<T>::tryPush(T&& item) {
    std::lock_guard<std::mutex> lock(mutex_);

    if (count_ >= capacity_) {
        return false;
    }

    buffer_[writePos_] = std::move(item);
    writePos_ = (writePos_ + 1) % capacity_;
    ++count_;

    cvNotEmpty_.notify_one();
    return true;
}

template<typename T>
bool FrameQueue<T>::tryPop(T& item) {
    std::lock_guard<std::mutex> lock(mutex_);

    if (count_ == 0) {
        return false;
    }

    item = std::move(buffer_[readPos_]);
    readPos_ = (readPos_ + 1) % capacity_;
    --count_;

    cvNotFull_.notify_one();
    return true;
}

template<typename T>
bool FrameQueue<T>::pop(T& item, int timeoutMs) {
    std::unique_lock<std::mutex> lock(mutex_);

    if (blocking_) {
        auto timeout = std::chrono::milliseconds(timeoutMs);
        bool signaled = cvNotEmpty_.wait_for(lock, timeout, [this]() {
            return count_ > 0 || !running_;
        });

        if (!signaled) {
            return false;
        }
    }

    if (count_ == 0) {
        return false;
    }

    item = std::move(buffer_[readPos_]);
    readPos_ = (readPos_ + 1) % capacity_;
    --count_;

    cvNotFull_.notify_one();
    return true;
}

template<typename T>
bool FrameQueue<T>::isEmpty() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return count_ == 0;
}

template<typename T>
bool FrameQueue<T>::isFull() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return count_ >= capacity_;
}

template<typename T>
size_t FrameQueue<T>::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return count_;
}

template<typename T>
void FrameQueue<T>::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    count_ = 0;
    writePos_ = 0;
    readPos_ = 0;
}

template<typename T>
void FrameQueue<T>::setBlocking(bool blocking) {
    std::lock_guard<std::mutex> lock(mutex_);
    blocking_ = blocking;
    if (!blocking_) {
        cvNotEmpty_.notify_all();
        cvNotFull_.notify_all();
    }
}

#endif // FRAME_QUEUE_H
