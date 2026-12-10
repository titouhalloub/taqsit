#include "domain/date.h"
#include "domain/installment_schedule.h"
#include "domain/money.h"
#include "domain/shortfall_treatment.h"
#include "storage/database.h"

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
    assert(database.scalarInt("PRAGMA user_version;") == 1);
    assert(database.scalarInt("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%';") == 11);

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

    std::cout << "All Taqsit domain tests passed.\n";
    return 0;
}
