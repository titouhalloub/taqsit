#pragma once

#include <cstdint>
#include <limits>
#include <stdexcept>

namespace taqsit {

// Monetary values are whole Algerian dinars (DZD), never floating-point.
class Money {
public:
    constexpr Money() noexcept = default;
    explicit constexpr Money(std::int64_t dinars) noexcept : dinars_(dinars) {}

    constexpr std::int64_t dinars() const noexcept { return dinars_; }

    friend constexpr bool operator==(Money a, Money b) noexcept { return a.dinars_ == b.dinars_; }
    friend constexpr bool operator!=(Money a, Money b) noexcept { return !(a == b); }
    friend constexpr bool operator<(Money a, Money b) noexcept { return a.dinars_ < b.dinars_; }
    friend constexpr bool operator<=(Money a, Money b) noexcept { return a.dinars_ <= b.dinars_; }
    friend constexpr bool operator>(Money a, Money b) noexcept { return b < a; }
    friend constexpr bool operator>=(Money a, Money b) noexcept { return b <= a; }

    friend Money operator+(Money a, Money b) {
        if ((b.dinars_ > 0 && a.dinars_ > std::numeric_limits<std::int64_t>::max() - b.dinars_) ||
            (b.dinars_ < 0 && a.dinars_ < std::numeric_limits<std::int64_t>::min() - b.dinars_)) {
            throw std::overflow_error("DZD amount overflow");
        }
        return Money(a.dinars_ + b.dinars_);
    }

    friend Money operator-(Money a, Money b) {
        if (b.dinars_ == std::numeric_limits<std::int64_t>::min()) {
            throw std::overflow_error("DZD amount overflow");
        }
        return a + Money(-b.dinars_);
    }

private:
    std::int64_t dinars_ = 0;
};

} // namespace taqsit
