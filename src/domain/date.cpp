#include "domain/date.h"

#include <stdexcept>

namespace taqsit {
namespace {

bool isLeapYear(int year) noexcept {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

int daysInMonth(int year, int month) noexcept {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month == 2 && isLeapYear(year)) return 29;
    return days[month - 1];
}

} // namespace

bool Date::isValid() const noexcept {
    return year >= 1 && month >= 1 && month <= 12 &&
           day >= 1 && day <= daysInMonth(year, month);
}

Date addMonthsClamped(Date date, int months) {
    if (!date.isValid()) throw std::invalid_argument("Invalid source date");

    const long long zeroBased = static_cast<long long>(date.year) * 12LL +
                                (date.month - 1) + months;
    if (zeroBased < 12 || zeroBased > static_cast<long long>(2147483647) * 12LL) {
        throw std::out_of_range("Date outside supported range");
    }

    const int year = static_cast<int>(zeroBased / 12LL);
    const int month = static_cast<int>(zeroBased % 12LL) + 1;
    const int day = date.day < daysInMonth(year, month) ? date.day : daysInMonth(year, month);
    return Date{year, month, day};
}

} // namespace taqsit
