#pragma once

#include "domain/money.h"

#include <cstdint>
#include <limits>
#include <stdexcept>

namespace taqsit {

// Rates are stored as basis points: 100 = 1.00%, 1250 = 12.50%.
// Interest is rounded half-up to the nearest whole Algerian dinar.
inline Money calculateInstallmentInterest(Money originalPrice, std::int32_t rateBasisPoints) {
    if (originalPrice.dinars() < 0) throw std::invalid_argument("Original price cannot be negative");
    if (rateBasisPoints < 0 || rateBasisPoints > 100000)
        throw std::invalid_argument("Interest rate must be between 0% and 1000%");

    // Split before multiplying so this remains portable to 32-bit MinGW,
    // which does not support the GCC __int128 extension.
    constexpr std::int64_t denominator = 10000;
    const auto price = originalPrice.dinars();
    const auto rate = static_cast<std::int64_t>(rateBasisPoints);
    const auto whole = price / denominator;
    const auto remainder = price % denominator;

    if (rate != 0 && whole > std::numeric_limits<std::int64_t>::max() / rate)
        throw std::overflow_error("Calculated interest exceeds supported DZD range");

    const auto base = whole * rate;
    const auto fractional = (remainder * rate + denominator / 2) / denominator;
    if (base > std::numeric_limits<std::int64_t>::max() - fractional)
        throw std::overflow_error("Calculated interest exceeds supported DZD range");

    return Money(base + fractional);
}

inline Money calculateInstallmentSalePrice(Money originalPrice, std::int32_t rateBasisPoints) {
    return originalPrice + calculateInstallmentInterest(originalPrice, rateBasisPoints);
}

} // namespace taqsit
