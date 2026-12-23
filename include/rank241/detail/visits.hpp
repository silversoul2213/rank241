#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace rank241::detail {

class Visits {
public:
    void reset(std::size_t slots) {
        if (marks_.size() < slots) {
            marks_.resize(slots);
        }
        if (++epoch_ == 0) {
            std::ranges::fill(marks_, 0);
            epoch_ = 1;
        }
    }

    [[nodiscard]] bool mark(std::uint32_t slot) noexcept {
        if (marks_[slot] == epoch_) {
            return false;
        }
        marks_[slot] = epoch_;
        return true;
    }

    [[nodiscard]] std::size_t bytes() const noexcept {
        return marks_.capacity() * sizeof(std::uint32_t);
    }

private:
    std::vector<std::uint32_t> marks_;
    std::uint32_t epoch_ = 0;
};

} // namespace rank241::detail
