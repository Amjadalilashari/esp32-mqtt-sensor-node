#pragma once

#include <stddef.h>

// Fixed-size FIFO that overwrites the oldest entry when full.
// No heap, so it can also live in RTC memory across deep sleep.
template <typename T, size_t N>
class RingBuffer {
public:
    void push(const T &item)
    {
        items_[(head_ + count_) % N] = item;
        if (count_ < N)
            count_++;
        else {
            head_ = (head_ + 1) % N;   // full: drop the oldest
            dropped_++;
        }
    }

    // Oldest entry, without removing it
    const T &front() const { return items_[head_]; }
    const T &at(size_t i) const { return items_[(head_ + i) % N]; }

    void pop()
    {
        if (count_) {
            head_ = (head_ + 1) % N;
            count_--;
        }
    }

    size_t size() const { return count_; }
    bool empty() const { return count_ == 0; }
    static constexpr size_t capacity() { return N; }
    unsigned long dropped() const { return dropped_; }
    void clear() { head_ = count_ = 0; }

private:
    T items_[N];
    size_t head_ = 0;
    size_t count_ = 0;
    unsigned long dropped_ = 0;
};
