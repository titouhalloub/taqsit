#include "domain/date.h"
#include "domain/installment_schedule.h"
#include "domain/money.h"
#include "domain/interest.h"
#include "domain/additional_payment.h"
#include "domain/shortfall_treatment.h"
#include "application/payment_service.h"
#include "application/additional_payment_service.h"
#include "application/master_data_service.h"
#include "storage/database.h"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace taqsit;

int main() {
    // Interest uses integer basis points and half-up DZD rounding.
    assert(calculateInstallmentInterest(Money(100000), 1000) == Money(10000));
    assert(calculateInstallmentInterest(Money(101), 5000) == Money(51));
    assert(calculateInstallmentSalePrice(Money(25000), 1250) == Money(28125));
    bool interestRejected = false;
    try { (void)calculateInstallmentInterest(Money(1000), -1); }
    catch (const std::invalid_argument&) { interestRejected = true; }
    assert(interestRejected);

    // Additional payments are spread evenly with stable DZD remainder handling.
    const auto extraSplit = distributeAdditionalPayment(Money(100), {Money(1000), Money(1000), Money(1000)});
    assert(extraSplit.size() == 3 && extraSplit[0] == Money(34) && extraSplit[1] == Money(33) && extraSplit[2] == Money(33));
    const auto cappedSplit = distributeAdditionalPayment(Money(50), {Money(5), Money(100), Money(100)});
    assert(cappedSplit[0] == Money(5) && cappedSplit[1] == Money(23) && cappedSplit[2] == Money(22));
    bool extraRejected = false;
    try { (void)distributeAdditionalPayment(Money(101), {Money(50), Money(50)}); }
    catch (const std::invalid_argument&) { extraRejected = true; }
    assert(extraRejected);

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

    // Shortfall treatment: transfer requires an explicitly selected, different installment.
    auto transfer = buildShortfallTreatmentPlan(
        10, 20, 30, 40, Money(3000),
        ShortfallTreatment::TransferToInstallment, 11
    );
    assert(transfer.amount == Money(3000));
    assert(transfer.targetKind == ShortfallTargetKind::Installment);
    assert(transfer.targetInstallmentId && *transfer.targetInstallmentId == 11);

    // Deferred debt and arrears each have their own exclusive target kind.
    auto deferred = buildShortfallTreatmentPlan(
        10, 21, 30, 40, Money(3000), ShortfallTreatment::DeferAsSeparateDebt
    );
    assert(deferred.targetKind == ShortfallTargetKind::DeferredDebt);
    assert(!deferred.targetInstallmentId);

    auto arrears = buildShortfallTreatmentPlan(
        10, 22, 30, 40, Money(3000), ShortfallTreatment::KeepAsArrears
    );
    assert(arrears.targetKind == ShortfallTargetKind::Arrears);
    assert(!arrears.targetInstallmentId);

    // Invalid or ambiguous treatment choices are rejected.
    rejected = false;
    try {
        (void)buildShortfallTreatmentPlan(10, 20, 30, 40, Money(3000),
            ShortfallTreatment::TransferToInstallment);
    } catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);

    rejected = false;
    try {
        (void)buildShortfallTreatmentPlan(10, 20, 30, 40, Money(3000),
            ShortfallTreatment::TransferToInstallment, 10);
    } catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);

    rejected = false;
    try {
        (void)buildShortfallTreatmentPlan(10, 20, 30, 40, Money(0),
            ShortfallTreatment::KeepAsArrears);
    } catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);

    rejected = false;
    try {
        (void)buildShortfallTreatmentPlan(10, 20, 30, 40, Money(3000),
            ShortfallTreatment::KeepAsArrears, 12);
    } catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);


    // SQLite schema migration is repeatable and enforces ownership boundaries.
    Database database(":memory:");
    database.migrate();
    database.migrate();
    assert(database.scalarInt("PRAGMA user_version;") == 5);
    assert(database.scalarInt("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%';") == 18);

    // Standalone debts are independent of beneficiaries/contracts and accept
    // arbitrary partial payments without an installment schedule.
    database.execute("INSERT INTO independent_debts(debtor_name,description,original_amount_dzd,created_at) VALUES('Outside customer','Private sale',25000,'2027-01-02');");
    const auto standaloneDebtId = database.scalarInt("SELECT id FROM independent_debts WHERE debtor_name='Outside customer';");
    database.execute("INSERT INTO independent_debt_payments(debt_id,receipt_number,paid_at,amount_dzd) VALUES(" +
        std::to_string(standaloneDebtId) + ",'ID-001','2027-01-10',7000);");
    database.execute("INSERT INTO independent_debt_payments(debt_id,receipt_number,paid_at,amount_dzd) VALUES(" +
        std::to_string(standaloneDebtId) + ",'ID-002','2027-04-15',8000);");
    assert(database.scalarInt("SELECT original_amount_dzd-(SELECT SUM(amount_dzd) FROM independent_debt_payments WHERE debt_id=independent_debts.id) FROM independent_debts WHERE id=" +
        std::to_string(standaloneDebtId) + ";") == 10000);

    database.execute("INSERT INTO beneficiaries(id, beneficiary_number, full_name, registered_at) VALUES (1, 'B-001', 'Test One', '2027-01-01');");
    database.execute("INSERT INTO beneficiaries(id, beneficiary_number, full_name, registered_at) VALUES (2, 'B-002', 'Test Two', '2027-01-01');");
    database.execute("INSERT INTO contracts(id, contract_number, beneficiary_id, item_description, total_price_dzd, down_payment_dzd, financed_balance_dzd, installment_count, installment_amount_dzd, first_due_date) VALUES (1, 'C-001', 1, 'Item', 10000, 0, 10000, 1, 10000, '2027-02-01');");
    database.execute("INSERT INTO contracts(id, contract_number, beneficiary_id, item_description, total_price_dzd, down_payment_dzd, financed_balance_dzd, installment_count, installment_amount_dzd, first_due_date) VALUES (2, 'C-002', 2, 'Item', 10000, 0, 10000, 1, 10000, '2027-02-01');");
    database.execute("INSERT INTO installments(id, contract_id, sequence_number, due_date, scheduled_amount_dzd) VALUES (1, 1, 1, '2027-02-01', 10000);");
    database.execute("INSERT INTO installments(id, contract_id, sequence_number, due_date, scheduled_amount_dzd) VALUES (2, 2, 1, '2027-02-01', 10000);");
    database.execute("INSERT INTO payments(id, receipt_number, contract_id, paid_at, amount_dzd) VALUES (1, 'R-001', 1, '2027-02-01', 7000);");
    database.execute("INSERT INTO payment_allocations(payment_id, target_type, target_id, amount_dzd) VALUES (1, 'installment', 1, 7000);");

    rejected = false;
    try {
        database.execute("INSERT INTO payment_allocations(payment_id, target_type, target_id, amount_dzd) VALUES (1, 'installment', 2, 1);");
    } catch (const std::runtime_error&) { rejected = true; }
    assert(rejected);

    rejected = false;
    try {
        database.execute("INSERT INTO shortfall_events(source_installment_id, source_payment_id, shortfall_amount_dzd, treatment, target_installment_id) VALUES (1, 1, 3000, 'transfer_to_installment', 1);");
    } catch (const std::runtime_error&) { rejected = true; }
    assert(rejected);

    // Transactional installment payment and three shortfall paths.
    Database paymentDb(":memory:");
    paymentDb.migrate();
    paymentDb.execute("INSERT INTO beneficiaries(id,beneficiary_number,full_name,registered_at) VALUES(1,'B-1','Beneficiary','2027-01-01');");
    paymentDb.execute("INSERT INTO contracts(id,contract_number,beneficiary_id,item_description,total_price_dzd,down_payment_dzd,financed_balance_dzd,installment_count,installment_amount_dzd,first_due_date) VALUES(1,'C-1',1,'Item',30000,0,30000,3,10000,'2027-01-01');");
    paymentDb.execute("INSERT INTO installments(id,contract_id,sequence_number,due_date,scheduled_amount_dzd) VALUES(1,1,1,'2027-01-01',10000);");
    paymentDb.execute("INSERT INTO installments(id,contract_id,sequence_number,due_date,scheduled_amount_dzd) VALUES(2,1,2,'2027-02-01',10000);");
    PaymentService paymentService(paymentDb);
    InstallmentPaymentRequest transferRequest{1,"R-100","2027-01-01",Money(7000),"cash","",ShortfallTreatment::TransferToInstallment,2};
    auto postedTransfer = paymentService.postInstallmentPayment(transferRequest);
    assert(postedTransfer.shortfall == Money(3000));
    assert(postedTransfer.shortfallEventId.has_value());
    assert(paymentDb.scalarInt("SELECT COUNT(*) FROM installment_adjustments WHERE shortfall_event_id=(SELECT id FROM shortfall_events WHERE source_payment_id=(SELECT id FROM payments WHERE receipt_number='R-100'));") == 2);
    assert(paymentDb.scalarInt("SELECT SUM(amount_dzd) FROM installment_adjustments WHERE installment_id=1 AND status='active';") == -3000);
    assert(paymentDb.scalarInt("SELECT SUM(amount_dzd) FROM installment_adjustments WHERE installment_id=2 AND status='active';") == 3000);
    assert(paymentDb.scalarInt("SELECT scheduled_amount_dzd FROM installments WHERE id=2;") == 13000);
    paymentDb.execute("INSERT INTO installments(id,contract_id,sequence_number,due_date,scheduled_amount_dzd) VALUES(3,1,3,'2027-03-01',10000);");
    InstallmentPaymentRequest debtRequest{3,"R-101","2027-03-01",Money(6000),"cash","",ShortfallTreatment::DeferAsSeparateDebt,std::nullopt};
    auto postedDebt = paymentService.postInstallmentPayment(debtRequest);
    assert(postedDebt.shortfall == Money(4000));
    assert(paymentDb.scalarInt("SELECT COUNT(*) FROM deferred_debts WHERE source_shortfall_event_id=(SELECT id FROM shortfall_events WHERE source_payment_id=(SELECT id FROM payments WHERE receipt_number='R-101'));") == 1);
    const auto deferredDebtId = paymentDb.scalarInt("SELECT id FROM deferred_debts LIMIT 1;");
    auto partialDebtSettlement = paymentService.postObligationSettlement(ObligationKind::DeferredDebt,
        ObligationSettlementRequest{deferredDebtId,"R-105","2027-03-02",Money(1500),"cash","partial debt settlement"});
    assert(partialDebtSettlement.outstandingAfter == Money(2500));
    auto finalDebtSettlement = paymentService.postObligationSettlement(ObligationKind::DeferredDebt,
        ObligationSettlementRequest{deferredDebtId,"R-106","2027-03-03",Money(2500),"cash","final debt settlement"});
    assert(finalDebtSettlement.outstandingAfter == Money(0));
    assert(paymentDb.scalarInt("SELECT COUNT(*) FROM deferred_debts WHERE id=" + std::to_string(deferredDebtId) + " AND status='settled';") == 1);

    paymentDb.execute("INSERT INTO installments(id,contract_id,sequence_number,due_date,scheduled_amount_dzd) VALUES(4,1,4,'2027-04-01',5000);");
    InstallmentPaymentRequest fullRequest{4,"R-102","2027-04-01",Money(5000),"cash","",std::nullopt,std::nullopt};
    auto postedFull = paymentService.postInstallmentPayment(fullRequest);
    assert(postedFull.shortfall == Money(0));
    assert(!postedFull.shortfallEventId);
    paymentDb.execute("INSERT INTO installments(id,contract_id,sequence_number,due_date,scheduled_amount_dzd) VALUES(5,1,5,'2027-05-01',5000);");
    InstallmentPaymentRequest arrearsRequest{5,"R-103","2027-05-01",Money(2000),"cash","",ShortfallTreatment::KeepAsArrears,std::nullopt};
    auto postedArrears = paymentService.postInstallmentPayment(arrearsRequest);
    assert(postedArrears.shortfall == Money(3000));
    assert(paymentDb.scalarInt("SELECT COUNT(*) FROM arrears WHERE source_shortfall_event_id=(SELECT id FROM shortfall_events WHERE source_payment_id=(SELECT id FROM payments WHERE receipt_number='R-103'));") == 1);
    const auto arrearsId = paymentDb.scalarInt("SELECT id FROM arrears LIMIT 1;");
    auto partialArrearsSettlement = paymentService.postObligationSettlement(ObligationKind::Arrears,
        ObligationSettlementRequest{arrearsId,"R-107","2027-05-03",Money(1000),"cash","partial arrears settlement"});
    assert(partialArrearsSettlement.outstandingAfter == Money(2000));
    auto finalArrearsSettlement = paymentService.postObligationSettlement(ObligationKind::Arrears,
        ObligationSettlementRequest{arrearsId,"R-108","2027-05-04",Money(2000),"cash","final arrears settlement"});
    assert(finalArrearsSettlement.outstandingAfter == Money(0));
    assert(paymentDb.scalarInt("SELECT COUNT(*) FROM arrears WHERE id=" + std::to_string(arrearsId) + " AND status='settled';") == 1);

    rejected = false;
    try {
        InstallmentPaymentRequest missingChoice{5,"R-104","2027-05-02",Money(1000),"cash","",std::nullopt,std::nullopt};
        (void)paymentService.postInstallmentPayment(missingChoice);
    } catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);


    // Reversal is an append-only, reasoned accounting operation.
    rejected = false;
    try { paymentService.reversePayment(postedDebt.paymentId, "Correct source payment"); }
    catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);

    paymentService.reversePayment(finalDebtSettlement.paymentId, "Duplicate receipt correction");
    assert(paymentDb.scalarInt("SELECT status='open' FROM deferred_debts WHERE id=" + std::to_string(deferredDebtId) + ";") == 1);
    paymentService.reversePayment(partialDebtSettlement.paymentId, "Duplicate receipt correction");
    paymentService.reversePayment(postedDebt.paymentId, "Original partial payment entered against wrong account");
    assert(paymentDb.scalarInt("SELECT status='cancelled' FROM deferred_debts WHERE id=" + std::to_string(deferredDebtId) + ";") == 1);
    assert(paymentDb.scalarInt("SELECT status='reversed' FROM shortfall_events WHERE source_payment_id=" + std::to_string(postedDebt.paymentId) + ";") == 1);
    assert(paymentDb.scalarInt("SELECT status='unpaid' FROM installments WHERE id=3;") == 1);
    assert(paymentDb.scalarInt("SELECT COUNT(*) FROM payment_reversals WHERE payment_id=" + std::to_string(postedDebt.paymentId) + " AND reason='Original partial payment entered against wrong account';") == 1);

    paymentService.reversePayment(postedTransfer.paymentId, "Transfer was recorded on the wrong installment");
    assert(paymentDb.scalarInt("SELECT scheduled_amount_dzd FROM installments WHERE id=2;") == 10000);
    assert(paymentDb.scalarInt("SELECT status='unpaid' FROM installments WHERE id=1;") == 1);
    assert(paymentDb.scalarInt("SELECT status='reversed' FROM installment_adjustments WHERE shortfall_event_id=" + std::to_string(*postedTransfer.shortfallEventId) + " AND kind='shortfall_transfer_in';") == 1);

    rejected = false;
    try { paymentService.reversePayment(postedArrears.paymentId, "Wrong treatment"); }
    catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);
    paymentService.reversePayment(finalArrearsSettlement.paymentId, "Settlement receipt voided");
    paymentService.reversePayment(partialArrearsSettlement.paymentId, "Settlement receipt voided");
    assert(paymentDb.scalarInt("SELECT status='open' FROM arrears WHERE id=" + std::to_string(arrearsId) + ";") == 1);
    paymentService.reversePayment(postedArrears.paymentId, "Original partial payment corrected");
    assert(paymentDb.scalarInt("SELECT status='cancelled' FROM arrears WHERE id=" + std::to_string(arrearsId) + ";") == 1);
    assert(paymentDb.scalarInt("SELECT status='unpaid' FROM installments WHERE id=5;") == 1);

    paymentService.reversePayment(postedFull.paymentId, "Receipt was issued in error");
    assert(paymentDb.scalarInt("SELECT status='unpaid' FROM installments WHERE id=4;") == 1);
    rejected = false;
    try { paymentService.reversePayment(postedFull.paymentId, "Second reversal attempt"); }
    catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);

    // Beneficiary limit, archival, contract creation, and schedule persistence.
    Database masterDb(":memory:");
    masterDb.migrate();
    BeneficiaryService beneficiaries(masterDb);
    beneficiaries.setActiveLimit(1);
    const auto firstBeneficiary = beneficiaries.create(NewBeneficiary{"Customer One","555","Address","2027-01-01"});
    assert(firstBeneficiary.beneficiaryNumber == "B-000001");
    auto listedBeneficiaries = beneficiaries.list();
    assert(listedBeneficiaries.size() == 1);
    assert(listedBeneficiaries.front().fullName == "Customer One");
    assert(listedBeneficiaries.front().status == "active");
    beneficiaries.update(firstBeneficiary.id, "Customer One Corrected", "556", "New Address");
    listedBeneficiaries = beneficiaries.list();
    assert(listedBeneficiaries.front().fullName == "Customer One Corrected");
    assert(listedBeneficiaries.front().phone == "556");
    assert(masterDb.scalarInt("SELECT COUNT(*) FROM audit_log WHERE entity_type='beneficiary' AND action='updated';") == 1);
    rejected = false;
    try { (void)beneficiaries.create(NewBeneficiary{"Customer Two","","","2027-01-02"}); }
    catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);
    ContractService contracts(masterDb);
    const auto contract = contracts.create(NewContract{firstBeneficiary.id,"Refrigerator",Money(10001),Money(1),3,Date{2027,1,31}});
    assert(contract.financedBalance == Money(10000));
    assert(masterDb.scalarInt("SELECT COUNT(*) FROM installments WHERE contract_id=1;") == 3);
    const auto listedContracts = contracts.listForBeneficiary(firstBeneficiary.id);
    assert(listedContracts.size() == 1);
    assert(listedContracts.front().contractNumber == "C-000001");
    assert(listedContracts.front().financedBalance == Money(10000));
    const auto listedInstallments = contracts.listInstallments(contract.id);
    assert(listedInstallments.size() == 3);
    assert(listedInstallments.front().scheduledAmount == Money(3334));
    assert(masterDb.scalarInt("SELECT SUM(scheduled_amount_dzd) FROM installments WHERE contract_id=1;") == 10000);
    assert(masterDb.scalarInt("SELECT scheduled_amount_dzd FROM installments WHERE contract_id=1 AND sequence_number=1;") == 3334);
    // Legacy contracts are migrated to a single immutable legacy item.
    assert(masterDb.scalarInt("SELECT COUNT(*) FROM contract_items WHERE contract_id=1 AND is_legacy=1;") == 1);
    const auto itemizedContract = contracts.create(NewContract{firstBeneficiary.id,"",Money(0),Money(0),2,
        Date{2027,4,1},{{"Heater",Money(20000),1000},{"Fan",Money(10000),500}}});
    assert(masterDb.scalarInt("SELECT total_price_dzd FROM contracts WHERE id=" + std::to_string(itemizedContract.id) + ";") == 32500);
    assert(masterDb.scalarInt("SELECT COUNT(*) FROM contract_items WHERE contract_id=" + std::to_string(itemizedContract.id) + " AND is_legacy=0;") == 2);
    AdditionalPaymentService extraPayments(masterDb);
    const auto extraId = extraPayments.post({contract.id,"EXTRA-001","2027-02-01",Money(3000),"cash","Equal reduction",AdditionalPaymentTreatment::ReduceInstallments});
    const auto reducedSchedule = contracts.listInstallments(contract.id);
    assert(reducedSchedule[0].scheduledAmount == Money(2334));
    assert(reducedSchedule[1].scheduledAmount == Money(2333));
    assert(reducedSchedule[2].scheduledAmount == Money(2333));
    extraPayments.reverse(extraId,"Test reversal");
    assert(contracts.listInstallments(contract.id)[0].scheduledAmount == Money(3334));
    const auto balanceOnlyId = extraPayments.post({contract.id,"EXTRA-002","2027-02-02",Money(500),"cash","Balance only",AdditionalPaymentTreatment::ReduceContractBalanceOnly});
    assert(contracts.listInstallments(contract.id)[0].scheduledAmount == Money(3334));
    assert(extraPayments.listForContract(contract.id).size() == 2);
    extraPayments.reverse(balanceOnlyId,"Test reversal");

    assert(masterDb.scalarInt("SELECT COUNT(*) FROM installments WHERE contract_id=1 AND due_date IN ('2027-02-28','2027-03-31');") == 2);

    const auto cashContract = contracts.create(NewContract{
        firstBeneficiary.id,"Paid in full",Money(5000),Money(5000),3,Date{2027,2,1}});
    assert(masterDb.scalarInt("SELECT status='completed' FROM contracts WHERE id=" + std::to_string(cashContract.id) + ";") == 1);
    assert(masterDb.scalarInt("SELECT COUNT(*) FROM installments WHERE contract_id=" + std::to_string(cashContract.id) + " AND status='paid';") == 3);

    const auto editableContract = contracts.create(NewContract{
        firstBeneficiary.id,"Before correction",Money(5000),Money(0),2,Date{2027,2,15}});
    contracts.update(editableContract.id, NewContract{firstBeneficiary.id,"",Money(0),Money(1000),2,
        Date{2027,3,1},{{"Editable item",Money(7000),0}}});
    assert(masterDb.scalarInt("SELECT total_price_dzd FROM contracts WHERE id=" + std::to_string(editableContract.id) + ";") == 7000);
    assert(masterDb.scalarInt("SELECT COUNT(*) FROM installments WHERE contract_id=" + std::to_string(editableContract.id) + ";") == 2);
    auto editableInstallments = contracts.listInstallments(editableContract.id);
    PaymentService masterPayments(masterDb);
    masterPayments.postInstallmentPayment({editableInstallments.front().id,"EDIT-RECEIPT-1","2027-03-01",
        editableInstallments.front().scheduledAmount,"cash","",std::nullopt,std::nullopt});
    rejected = false;
    try {
        contracts.update(editableContract.id, NewContract{firstBeneficiary.id,"",Money(0),Money(1000),2,
            Date{2027,3,1},{{"Changed amount",Money(8000),0}}});
    } catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);
    contracts.update(editableContract.id, NewContract{firstBeneficiary.id,"",Money(0),Money(1000),2,
        Date{2027,3,1},{{"Corrected description",Money(7000),0}}});
    const auto correctedContracts = contracts.listForBeneficiary(firstBeneficiary.id);
    const auto corrected = std::find_if(correctedContracts.begin(), correctedContracts.end(),
        [&](const ContractListItem& item) { return item.id == editableContract.id; });
    assert(corrected != correctedContracts.end());
    assert(corrected->itemDescription == "Corrected description");
    rejected = false;
    try { (void)contracts.create(NewContract{firstBeneficiary.id,"Zero price",Money(0),Money(0),1,Date{2027,2,1}}); }
    catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);

    beneficiaries.close(firstBeneficiary.id,"Customer account closed by operator");
    listedBeneficiaries = beneficiaries.list();
    assert(listedBeneficiaries.front().status == "closed");
    assert(masterDb.scalarInt("SELECT COUNT(*) FROM contracts WHERE beneficiary_id=1;") == 4);
    const auto secondBeneficiary = beneficiaries.create(NewBeneficiary{"Customer Two","","","2027-01-02"});
    assert(secondBeneficiary.beneficiaryNumber == "B-000002");
    rejected = false;
    try { (void)contracts.create(NewContract{secondBeneficiary.id,"Invalid",Money(100),Money(101),2,Date{2027,1,1}}); }
    catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);


    // Portable SQLite backup, validation, and restore preserve the full database.
    const std::string backupPath = "taqsit_portable_test_backup.sqlite";
    std::remove(backupPath.c_str());
    masterDb.backupTo(backupPath);
    {
        Database backupCheck(backupPath);
        backupCheck.migrate();
        assert(backupCheck.scalarInt("SELECT COUNT(*) FROM beneficiaries;") == 2);
        backupCheck.execute("INSERT INTO beneficiaries(id,beneficiary_number,full_name,registered_at) VALUES(3,'B-000003','Backup-only','2027-01-03');");
    }
    masterDb.restoreFrom(backupPath);
    assert(masterDb.scalarInt("SELECT COUNT(*) FROM beneficiaries;") == 3);
    Database::validateBackup(backupPath);
    std::remove(backupPath.c_str());


    const std::string invalidBackupPath = "taqsit_invalid_test_backup.taqsit";
    {
        std::ofstream invalid(invalidBackupPath.c_str(), std::ios::binary);
        invalid << "not a Taqsit database";
    }
    rejected = false;
    try { Database::validateBackup(invalidBackupPath); }
    catch (const std::runtime_error&) { rejected = true; }
    assert(rejected);
    std::remove(invalidBackupPath.c_str());

    std::cout << "All Taqsit domain tests passed.\n";
    return 0;
}
