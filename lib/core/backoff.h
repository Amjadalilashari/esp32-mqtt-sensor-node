#pragma once

#include <stdint.h>

// Reconnect delay: doubles after every failure up to a ceiling, with
// +-25 % jitter so a room full of nodes that lost the broker at the same
// moment don't all come back at the same moment too.
class Backoff {
public:
    Backoff(uint32_t first_ms, uint32_t max_ms) : first_(first_ms), max_(max_ms), next_(first_ms) {}

    // rnd: any value 0..65535 (esp_random() on the target, fixed in tests)
    uint32_t next(uint16_t rnd)
    {
        uint32_t base = next_;
        next_ = next_ >= max_ / 2 ? max_ : next_ * 2;
        int32_t jitter = (int32_t)((int64_t)(base / 4) * ((int32_t)rnd - 32768) / 32768);
        return base + jitter;
    }

    void reset() { next_ = first_; }

private:
    uint32_t first_, max_, next_;
};
