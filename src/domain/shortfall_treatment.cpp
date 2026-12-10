#include "domain/shortfall_treatment.h"

#include <stdexcept>

namespace taqsit {

ShortfallTreatmentPlan buildShortfallTreatmentPlan(
    std::int64_t sourceInstallmentId,
    std::int64_t sourcePaymentId,
    std::int64_t beneficiaryId,
    std::int64_t contractId,
    Money shortfall,
    ShortfallTreatment treatment,
    std::optional<std::int64_t> targetInstallmentId
) {
    if (sourceInstallmentId <= 0 || sourcePaymentId <= 0 ||
        beneficiaryId <= 0 || contractId <= 0) {
        throw std::invalid_argument("Shortfall source and owner IDs must be positive");
    }
    if (shortfall.dinars() <= 0) {
        throw std::invalid_argument("Shortfall amount must be positive");
    }

    ShortfallTargetKind targetKind;
    switch (treatment) {
        case ShortfallTreatment::TransferToInstallment:
            if (!targetInstallmentId || *targetInstallmentId <= 0) {
                throw std::invalid_argument("A destination installment must be selected");
            }
            if (*targetInstallmentId == sourceInstallmentId) {
                throw std::invalid_argument("Shortfall cannot be transferred to its source installment");
            }
            targetKind = ShortfallTargetKind::Installment;
            break;

        case ShortfallTreatment::DeferAsSeparateDebt:
            if (targetInstallmentId) {
                throw std::invalid_argument("Deferred debt cannot have an installment destination");
            }
            targetKind = ShortfallTargetKind::DeferredDebt;
            break;

        case ShortfallTreatment::KeepAsArrears:
            if (targetInstallmentId) {
                throw std::invalid_argument("Arrears cannot have an installment destination");
            }
            targetKind = ShortfallTargetKind::Arrears;
            break;

        default:
            throw std::invalid_argument("Unknown shortfall treatment");
    }

    return ShortfallTreatmentPlan{
        sourceInstallmentId,
        sourcePaymentId,
        beneficiaryId,
        contractId,
        shortfall,
        treatment,
        targetKind,
        targetInstallmentId
    };
}

} // namespace taqsit
