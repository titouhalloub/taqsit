#pragma once

namespace taqsit {

struct Date {
    int year;
    int month; // 1..12
    int day;   // 1..31

    bool isValid() const noexcept;
};

// Add a number of calendar months. If the original day does not exist in
// the destination month, clamp to that month's last day.
Date addMonthsClamped(Date date, int months);

} // namespace taqsit
