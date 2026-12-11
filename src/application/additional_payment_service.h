#pragma once

#include "domain/money.h"
#include "storage/database.h"

#include <cstdint>
#include <string>
#include <vector>

namespace taqsit {
enum class AdditionalPaymentTreatment { ReduceInstallments, ReduceContractBalanceOnly };
struct AdditionalPaymentRequest {
    std::int64_t contractId;
    std::string receiptNumber;
    std::string paidAt;
    Money amount;
    std::string paymentMethod = "cash";
    std::string notes;
    AdditionalPaymentTreatment treatment = AdditionalPaymentTreatment::ReduceInstallments;
};
struct AdditionalPaymentRecord {
    std::int64_t id;
    std::int64_t contractId;
    std::string receiptNumber;
    std::string paidAt;
    Money amount;
    std::string treatment;
    std::string status;
};
class AdditionalPaymentService {
public:
    explicit AdditionalPaymentService(Database& database) : database_(database) {}
    std::int64_t post(const AdditionalPaymentRequest& request);
    void reverse(std::int64_t paymentId, const std::string& reason);
    std::vector<AdditionalPaymentRecord> listForContract(std::int64_t contractId) const;
private:
    Database& database_;
};
} // namespace taqsit