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
    const __int128 numerator = static_cast<__int128>(originalPrice.dinars()) * rateBasisPoints + 5000;
    const __int128 result = numerator / 10000;
    if (result > std::numeric_limits<std::int64_t>::max())
        throw std::overflow_error("Calculated interest exceeds supported DZD range");
    return Money(static_cast<std::int64_t>(result));
}

inline Money calculateInstallmentSalePrice(Money originalPrice, std::int32_t rateBasisPoints) {
    return originalPrice + calculateInstallmentInterest(originalPrice, rateBasisPoints);
}

} // namespace taqsit