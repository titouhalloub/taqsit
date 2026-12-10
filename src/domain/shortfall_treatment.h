#pragma once

#include "domain/money.h"

#include <cstdint>
#include <optional>

namespace taqsit {

enum class ShortfallTreatment {
    TransferToInstallment,
    DeferAsSeparateDebt,
    KeepAsArrears
};

enum class ShortfallTargetKind {
    Installment,
    DeferredDebt,
    Arrears
};

// A validated, immutable instruction for recording one shortfall treatment.
// Persistence code assigns the event/debt/arrears IDs inside one DB transaction.
struct ShortfallTreatmentPlan {
    std::int64_t sourceInstallmentId;
    std::int64_t sourcePaymentId;
    std::int64_t beneficiaryId;
    std::int64_t contractId;
    Money amount;
    ShortfallTreatment treatment;
    ShortfallTargetKind targetKind;
    std::optional<std::int64_t> targetInstallmentId;
};

// Builds a plan for exactly one treatment. Transfer destinations are explicitly
// selected by the operator and may not be the source installment.
ShortfallTreatmentPlan buildShortfallTreatmentPlan(
    std::int64_t sourceInstallmentId,
    std::int64_t sourcePaymentId,
    std::int64_t beneficiaryId,
    std::int64_t contractId,
    Money shortfall,
    ShortfallTreatment treatment,
    std::optional<std::int64_t> targetInstallmentId = std::nullopt
);

} // namespace taqsit
