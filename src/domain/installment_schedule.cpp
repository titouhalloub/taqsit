#include "domain/installment_schedule.h"

#include <stdexcept>

namespace taqsit {

std::vector<Installment> buildInstallmentSchedule(
    Money financedBalance,
    int count,
    Date firstDueDate
) {
    if (financedBalance.dinars() < 0) {
        throw std::invalid_argument("Financed balance cannot be negative");
    }
    if (count <= 0) {
        throw std::invalid_argument("Installment count must be positive");
    }
    if (!firstDueDate.isValid()) {
        throw std::invalid_argument("First due date is invalid");
    }

    const auto total = financedBalance.dinars();
    const auto base = total / count;
    const auto remainder = total % count;

    std::vector<Installment> result;
    result.reserve(static_cast<std::size_t>(count));

    for (int i = 0; i < count; ++i) {
        const auto amount = base + (i < remainder ? 1 : 0);
        result.push_back(Installment{
            i + 1,
            addMonthsClamped(firstDueDate, i),
            Money(amount)
        });
    }
    return result;
}

} // namespace taqsit
