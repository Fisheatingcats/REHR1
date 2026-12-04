#pragma once

#include <algorithm>

namespace heroroad {

class FixedClock {
public:
    explicit FixedClock(int hz) : step_(1.0 / hz) {}
    void addElapsed(double seconds) { accumulator_ += std::clamp(seconds, 0.0, 0.25); }
    bool consumeTick() {
        if (accumulator_ + 1e-12 < step_) { return false; }
        accumulator_ = std::max(0.0, accumulator_ - step_);
        return true;
    }
    void reset() { accumulator_ = 0.0; }
    double alpha() const { return accumulator_ / step_; }
private:
    double accumulator_ = 0.0;
    double step_;
};

} // namespace heroroad
