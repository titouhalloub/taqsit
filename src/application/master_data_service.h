#pragma once

#include "domain/date.h"
#include "domain/money.h"
#include "storage/database.h"

#include <cstdint>
#include <string>
#include <vector>
#include <vector>

namespace taqsit {

struct NewBeneficiary {
    std::string fullName;
    std::string phone;
    std::string address;
    std::string registeredAt;
};

struct BeneficiaryRecord {
    std::int64_t id;
    std::string beneficiaryNumber;
};

struct BeneficiaryListItem {
    std::int64_t id;
    std::string beneficiaryNumber;
    std::string fullName;
    std::string phone;
    std::string address;
    std::string status;
};

struct ContractItemInput {
    std::string description;
    Money originalPrice;
    std::int32_t interestRateBasisPoints = 0;
};

struct NewContract {
    std::int64_t beneficiaryId;
    std::string itemDescription;
    Money totalPrice;
    Money downPayment;
    int installmentCount;
    Date firstDueDate;
    std::vector<ContractItemInput> items;
};

struct ContractListItem {
    std::int64_t id;
    std::string contractNumber;
    std::string itemDescription;
    Money totalPrice;
    Money downPayment;
    Money financedBalance;
    int installmentCount;
    std::string status;
};

struct InstallmentListItem {
    std::int64_t id;
    int sequenceNumber;
    std::string dueDate;
    Money scheduledAmount;
    Money paidAmount;
    std::string status;
};

struct ContractRecord {
    std::int64_t id;
    std::string contractNumber;
    Money financedBalance;
    int installmentCount;
};

class BeneficiaryService {
public:
    explicit BeneficiaryService(Database& database) : database_(database) {}
    BeneficiaryRecord create(const NewBeneficiary& request);
    void update(std::int64_t beneficiaryId, const std::string& fullName,
                const std::string& phone, const std::string& address);
    std::vector<BeneficiaryListItem> list() const;
    void close(std::int64_t beneficiaryId, const std::string& reason);
    void setActiveLimit(std::int64_t limit);
private:
    Database& database_;
};

class ContractService {
public:
    explicit ContractService(Database& database) : database_(database) {}
    ContractRecord create(const NewContract& request);
    void update(std::int64_t contractId, const NewContract& request);
    std::vector<ContractListItem> listForBeneficiary(std::int64_t beneficiaryId) const;
    std::vector<InstallmentListItem> listInstallments(std::int64_t contractId) const;
private:
    Database& database_;
};

} // namespace taqsit
