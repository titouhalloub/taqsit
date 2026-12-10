#pragma once

#include "domain/money.h"
#include "domain/shortfall_treatment.h"
#include "storage/database.h"

#include <cstdint>
#include <optional>
#include <string>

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

private:
    Database& database_;
};

} // namespace taqsit
