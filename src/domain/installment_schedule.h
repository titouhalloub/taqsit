#pragma once

#include "domain/date.h"
#include "domain/money.h"

#include <vector>

namespace taqsit {

struct Installment {
    int sequenceNumber;
    Date dueDate;
    Money scheduledAmount;
};

// Splits the financed balance into count installments. Any remainder in DZD
// is distributed one dinar at a time to the earliest installments.
// The resulting schedule always sums exactly to the financed balance.
std::vector<Installment> buildInstallmentSchedule(
    Money financedBalance,
    int count,
    Date firstDueDate
);

} // namespace taqsit
