#pragma once

#include "domain/money.h"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace taqsit {

// Returns one reduction per input installment, preserving input order.
// Reductions are as equal as possible; any indivisible DZD remainder is
// assigned one dinar at a time from the earliest eligible installment.
inline std::vector<Money> distributeAdditionalPayment(Money amount, const std::vector<Money>& outstanding) {
    if (amount.dinars() <= 0) throw std::invalid_argument("Additional payment must be positive");
    std::vector<std::int64_t> remaining;
    remaining.reserve(outstanding.size());
    std::int64_t total = 0;
    for (const auto value : outstanding) {
        if (value.dinars() < 0) throw std::invalid_argument("Installment outstanding amount cannot be negative");
        if (value.dinars() > INT64_MAX - total) throw std::overflow_error("Outstanding amount overflow");
        total += value.dinars();
        remaining.push_back(value.dinars());
    }
    if (remaining.empty() || amount.dinars() > total)
        throw std::invalid_argument("Additional payment exceeds the outstanding installment balance");
    std::vector<std::int64_t> allocated(remaining.size(), 0);
    std::int64_t left = amount.dinars();
    while (left > 0) {
        std::size_t eligible = 0;
        for (const auto value : remaining) if (value > 0) ++eligible;
        if (eligible == 0) throw std::logic_error("Unable to distribute additional payment");
        const std::int64_t base = left / static_cast<std::int64_t>(eligible);
        if (base > 0) {
            for (std::size_t i = 0; i < remaining.size(); ++i) {
                if (remaining[i] == 0) continue;
                const auto take = remaining[i] < base ? remaining[i] : base;
                remaining[i] -= take; allocated[i] += take; left -= take;
            }
        }
        for (std::size_t i = 0; i < remaining.size() && left > 0; ++i) {
            if (remaining[i] > 0) { --remaining[i]; ++allocated[i]; --left; }
        }
    }
    std::vector<Money> result;
    result.reserve(allocated.size());
    for (const auto value : allocated) result.emplace_back(value);
    return result;
}

} // namespace taqsit