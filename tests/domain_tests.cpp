#include "domain/date.h"
#include "domain/installment_schedule.h"
#include "domain/money.h"
#include "domain/shortfall_treatment.h"

#include <cassert>
#include <cstdint>
#include <iostream>
#include <stdexcept>

using namespace taqsit;

int main() {
    // Exact split.
    auto exact = buildInstallmentSchedule(Money(30000), 3, Date{2027, 1, 15});
    assert(exact.size() == 3);
    assert(exact[0].scheduledAmount == Money(10000));
    assert(exact[1].scheduledAmount == Money(10000));
    assert(exact[2].scheduledAmount == Money(10000));

    // Integer remainder is assigned to the earliest installments.
    auto remainder = buildInstallmentSchedule(Money(10001), 3, Date{2027, 1, 15});
    assert(remainder[0].scheduledAmount == Money(3334));
    assert(remainder[1].scheduledAmount == Money(3334));
    assert(remainder[2].scheduledAmount == Money(3333));
    std::int64_t sum = 0;
    for (const auto& item : remainder) sum += item.scheduledAmount.dinars();
    assert(sum == 10001);

    // Month-end clamping: Jan 31 -> Feb 28 -> Mar 31.
    auto monthEnd = buildInstallmentSchedule(Money(300), 3, Date{2027, 1, 31});
    assert(monthEnd[0].dueDate.day == 31);
    assert(monthEnd[1].dueDate.month == 2 && monthEnd[1].dueDate.day == 28);
    assert(monthEnd[2].dueDate.month == 3 && monthEnd[2].dueDate.day == 31);

    // Leap-year February.
    auto leap = addMonthsClamped(Date{2028, 1, 31}, 1);
    assert(leap.month == 2 && leap.day == 29);

    bool rejected = false;
    try { (void)buildInstallmentSchedule(Money(-1), 2, Date{2027, 1, 1}); }
    catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);

    rejected = false;
    try { (void)buildInstallmentSchedule(Money(100), 0, Date{2027, 1, 1}); }
    catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);

    std::cout << "All Taqsit domain tests passed.\n";
    return 0;
}
