#pragma once
#include <stdint.h>
#include "SampleConfig.h"

// Pure, host-testable policy: sleep only after IDLE_MS of observed HIGH input.
// LOW (active button) resets the countdown. Unsigned subtraction tolerates
// millis() rollover. Call frequently; a slow application hook can miss edges.
class IdlePolicy {
    uint32_t lastLowOrStart_ = 0;
public:
    static constexpr uint32_t idleMs = SampleConfig::IDLE_MS;
    void begin(uint32_t now) { lastLowOrStart_ = now; }
    bool observe(uint32_t now, bool low) {
        if (low) {
            lastLowOrStart_ = now;
            return false;
        }
        return uint32_t(now - lastLowOrStart_) >= idleMs;
    }
};
