#pragma once

#include "domain/money.h"
#include "domain/shortfall_treatment.h"
#include "storage/database.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace taqsit {

struct InstallmentPaymentRequest {
    std::int64_t installmentId;
    std::string receiptNumber;
    std::string paidAt; // ISO-8601 date/time, supplied by the UI.
    Money amount;
    std::string paymentMethod = "cash";
    std::string notes;
    std::optional<ShortfallTreatment> shortfallTreatment;
    std::optional<std::int64_t> targetInstallmentId;
};

enum class ObligationKind { DeferredDebt, Arrears };

struct ObligationSettlementRequest {
    std::int64_t targetId;
    std::string receiptNumber;
    std::string paidAt;
    Money amount;
    std::string paymentMethod = "cash";
    std::string notes;
};

struct PaymentListItem {\n    std::int64_t id;\n    std::string receiptNumber;\n    std::string paidAt;\n    std::string beneficiaryName;\n    std::string contractNumber;\n    Money amount;\n    std::string status;\n};\n\nstruct ObligationListItem {
    std::int64_t id;
    std::int64_t contractId;
    std::string contractNumber;
    std::string beneficiaryName;
    Money originalAmount;
    Money settledAmount;
    Money outstandingAmount;
    std::string status;
};

struct ObligationSettlementResult {
    std::int64_t paymentId;
    Money outstandingAfter;
};

struct InstallmentPaymentResult {
    std::int64_t paymentId;
    std::optional<std::int64_t> shortfallEventId;
    Money shortfall;
};

class PaymentService {
public:
    explicit PaymentService(Database& database) : database_(database) {}

    // Posts one payment against one installment. A partial payment requires
    // exactly one shortfall treatment and is committed atomically.
    InstallmentPaymentResult postInstallmentPayment(const InstallmentPaymentRequest& request);

    std::vector<ObligationListItem> listObligations(ObligationKind kind) const;\n    std::vector<PaymentListItem> listPayments() const;

    // Deferred debts and arrears can be settled through multiple payments.
    ObligationSettlementResult postObligationSettlement(
        ObligationKind kind, const ObligationSettlementRequest& request);

    // Reverses a posted payment without deleting its original financial record.
    // A non-empty reason is mandatory; dependent settlements must be reversed first.
    void reversePayment(std::int64_t paymentId, const std::string& reason);

private:
    Database& database_;
};

} // namespace taqsit
