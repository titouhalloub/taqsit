#include "application/payment_service.h"

#include <sqlite3.h>
#include <stdexcept>
#include <string>

namespace taqsit {
namespace {

class Statement {
public:
    Statement(sqlite3* db, const char* sql) : db_(db) {
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt_, nullptr) != SQLITE_OK)
            fail("prepare");
    }
    ~Statement() { if (stmt_) sqlite3_finalize(stmt_); }
    sqlite3_stmt* get() const { return stmt_; }
    void close() { if (stmt_) { sqlite3_finalize(stmt_); stmt_ = nullptr; } }
    void bindInt(int index, std::int64_t value) {
        if (sqlite3_bind_int64(stmt_, index, value) != SQLITE_OK) fail("bind integer");
    }
    void bindText(int index, const std::string& value) {
        if (sqlite3_bind_text(stmt_, index, value.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK) fail("bind text");
    }
    void bindNull(int index) {
        if (sqlite3_bind_null(stmt_, index) != SQLITE_OK) fail("bind null");
    }
    bool row() {
        const int rc = sqlite3_step(stmt_);
        if (rc == SQLITE_ROW) return true;
        if (rc == SQLITE_DONE) return false;
        fail("step");
        return false;
    }
    void done() {
        const int rc = sqlite3_step(stmt_);
        if (rc != SQLITE_DONE) fail("write");
    }
    std::int64_t integer(int column) const { return sqlite3_column_int64(stmt_, column); }
    std::string string(int column) const {
        const auto* value = sqlite3_column_text(stmt_, column);
        return value ? reinterpret_cast<const char*>(value) : "";
    }
    bool isNull(int column) const { return sqlite3_column_type(stmt_, column) == SQLITE_NULL; }
private:
    [[noreturn]] void fail(const char* action) const {
        throw std::runtime_error(std::string("Payment database ") + action + " failed: " + sqlite3_errmsg(db_));
    }
    sqlite3* db_;
    sqlite3_stmt* stmt_ = nullptr;
};

void insertAudit(sqlite3* db, const char* entityType, std::int64_t entityId,
                 const char* action, const std::string& after, const std::string& reason) {
    Statement s(db, "INSERT INTO audit_log(entity_type,entity_id,action,after_json,reason) VALUES(?,?,?,?,?)");
    s.bindText(1, entityType);
    s.bindInt(2, entityId);
    s.bindText(3, action);
    s.bindText(4, after);
    s.bindText(5, reason);
    s.done();
}

} // namespace

InstallmentPaymentResult PaymentService::postInstallmentPayment(const InstallmentPaymentRequest& request) {
    if (request.installmentId <= 0) throw std::invalid_argument("Installment ID must be positive");
    if (request.receiptNumber.empty()) throw std::invalid_argument("Receipt number is required");
    if (request.paidAt.empty()) throw std::invalid_argument("Payment date is required");
    if (request.amount.dinars() <= 0) throw std::invalid_argument("Payment amount must be positive");

    sqlite3* db = database_.handle();
    database_.execute("BEGIN IMMEDIATE;");
    try {
        Statement installment(db,
            "SELECT i.contract_id, c.beneficiary_id, i.scheduled_amount_dzd, i.status, "
            "COALESCE((SELECT SUM(a.amount_dzd) FROM payment_allocations a "
            "JOIN payments p ON p.id=a.payment_id WHERE a.target_type='installment' "
            "AND a.target_id=i.id AND p.status='posted'),0), "
            "COALESCE((SELECT SUM(x.amount_dzd) FROM installment_adjustments x "
            "WHERE x.installment_id=i.id AND x.status='active' AND x.amount_dzd<0),0) "
            "FROM installments i JOIN contracts c ON c.id=i.contract_id WHERE i.id=?");
        installment.bindInt(1, request.installmentId);
        if (!installment.row()) throw std::invalid_argument("Installment does not exist");

        const auto contractId = installment.integer(0);
        const auto beneficiaryId = installment.integer(1);
        const auto scheduled = installment.integer(2);
        const auto allocated = installment.integer(4);
        const auto adjustments = installment.integer(5);
        const auto installmentStatus = installment.string(3);
        const auto outstanding = scheduled + adjustments - allocated;
        installment.close();
        if (installmentStatus == "cancelled") throw std::invalid_argument("Cannot pay a cancelled installment");
        if (outstanding <= 0) throw std::invalid_argument("Installment has no outstanding balance");
        if (request.amount.dinars() > outstanding) throw std::invalid_argument("Payment exceeds installment outstanding balance");

        const auto shortfall = outstanding - request.amount.dinars();
        if (shortfall > 0 && !request.shortfallTreatment)
            throw std::invalid_argument("A partial payment requires one of the three shortfall treatments");
        if (shortfall == 0 && (request.shortfallTreatment || request.targetInstallmentId))
            throw std::invalid_argument("A fully paid installment cannot have a shortfall treatment");

        if (shortfall > 0) {
            Statement prior(db, "SELECT COUNT(*) FROM shortfall_events WHERE source_installment_id=? AND status='active'");
            prior.bindInt(1, request.installmentId);
            if (!prior.row() || prior.integer(0) != 0)
                throw std::invalid_argument("This installment already has an active shortfall treatment");
        }

        std::optional<std::int64_t> targetId = request.targetInstallmentId;
        if (shortfall > 0) {
            const auto treatment = *request.shortfallTreatment;
            if (treatment == ShortfallTreatment::TransferToInstallment) {
                if (!targetId || *targetId == request.installmentId)
                    throw std::invalid_argument("Choose a different destination installment");
                Statement target(db, "SELECT contract_id,status FROM installments WHERE id=?");
                target.bindInt(1, *targetId);
                if (!target.row() || target.integer(0) != contractId || target.string(1) == "cancelled" || target.string(1) == "paid")
                    throw std::invalid_argument("Destination installment must belong to the same contract and be active");
            } else {
                if (targetId) throw std::invalid_argument("Only transfer treatment accepts a destination installment");
            }
        }

        Statement payment(db,
            "INSERT INTO payments(receipt_number,contract_id,paid_at,amount_dzd,payment_method,notes) VALUES(?,?,?,?,?,?)");
        payment.bindText(1, request.receiptNumber);
        payment.bindInt(2, contractId);
        payment.bindText(3, request.paidAt);
        payment.bindInt(4, request.amount.dinars());
        payment.bindText(5, request.paymentMethod.empty() ? "cash" : request.paymentMethod);
        payment.bindText(6, request.notes);
        payment.done();
        const auto paymentId = sqlite3_last_insert_rowid(db);

        Statement allocation(db,
            "INSERT INTO payment_allocations(payment_id,target_type,target_id,amount_dzd) VALUES(?,'installment',?,?)");
        allocation.bindInt(1, paymentId);
        allocation.bindInt(2, request.installmentId);
        allocation.bindInt(3, request.amount.dinars());
        allocation.done();

        std::optional<std::int64_t> eventId;
        if (shortfall > 0) {
            const auto treatment = *request.shortfallTreatment;
            const char* treatmentName =
                treatment == ShortfallTreatment::TransferToInstallment ? "transfer_to_installment" :
                treatment == ShortfallTreatment::DeferAsSeparateDebt ? "defer_as_debt" : "keep_as_arrears";

            Statement event(db,
                R"(,"shortfall_amount_dzd":)" + std::to_string(shortfall) + "}", reason);
                "VALUES(?,?,?,?,?)");
            event.bindInt(1, request.installmentId);
            event.bindInt(2, paymentId);
            event.bindInt(3, shortfall);
            event.bindText(4, treatmentName);
            if (targetId) event.bindInt(5, *targetId); else event.bindNull(5);
            event.done();
            eventId = sqlite3_last_insert_rowid(db);

            Statement sourceAdjustment(db,
                "INSERT INTO installment_adjustments(installment_id,shortfall_event_id,amount_dzd,kind) VALUES(?,?,?,'shortfall_reclassification')");
            sourceAdjustment.bindInt(1, request.installmentId);
            sourceAdjustment.bindInt(2, *eventId);
            sourceAdjustment.bindInt(3, -shortfall);
            sourceAdjustment.done();

            if (treatment == ShortfallTreatment::TransferToInstallment) {
                Statement increaseTarget(db, "UPDATE installments SET scheduled_amount_dzd=scheduled_amount_dzd+? WHERE id=?");
                increaseTarget.bindInt(1, shortfall);
                increaseTarget.bindInt(2, *targetId);
                increaseTarget.done();

                Statement destinationAdjustment(db,
                    "INSERT INTO installment_adjustments(installment_id,shortfall_event_id,amount_dzd,kind) VALUES(?,?,?,'shortfall_transfer_in')");
                destinationAdjustment.bindInt(1, *targetId);
                destinationAdjustment.bindInt(2, *eventId);
                destinationAdjustment.bindInt(3, shortfall);
                destinationAdjustment.done();
            } else if (treatment == ShortfallTreatment::DeferAsSeparateDebt) {
                Statement debt(db,
                    "INSERT INTO deferred_debts(beneficiary_id,contract_id,source_shortfall_event_id,original_amount_dzd) VALUES(?,?,?,?)");
                debt.bindInt(1, beneficiaryId);
                debt.bindInt(2, contractId);
                debt.bindInt(3, *eventId);
                debt.bindInt(4, shortfall);
                debt.done();
            } else {
                Statement arrears(db,
                    "INSERT INTO arrears(beneficiary_id,contract_id,source_shortfall_event_id,original_amount_dzd) VALUES(?,?,?,?)");
                arrears.bindInt(1, beneficiaryId);
                arrears.bindInt(2, contractId);
                arrears.bindInt(3, *eventId);
                arrears.bindInt(4, shortfall);
                arrears.done();
            }

            insertAudit(db, "shortfall_event", *eventId, "created",
                std::string("{\"amount_dzd\":") + std::to_string(shortfall) +
                ",\"treatment\":\"" + treatmentName + "\"}", "Initial shortfall treatment");
        }

        Statement updateInstallment(db,
            "UPDATE installments SET paid_amount_dzd=paid_amount_dzd+?, status='paid' WHERE id=?");
        updateInstallment.bindInt(1, request.amount.dinars());
        updateInstallment.bindInt(2, request.installmentId);
        updateInstallment.done();

        insertAudit(db, "payment", paymentId, "posted",
            std::string("{\"installment_id\":") + std::to_string(request.installmentId) +
            ",\"amount_dzd\":" + std::to_string(request.amount.dinars()) + "}", "Payment posted");

        database_.execute("COMMIT;");
        return InstallmentPaymentResult{paymentId, eventId, Money(shortfall)};
    } catch (...) {
        try { database_.execute("ROLLBACK;"); } catch (...) {}
        throw;
    }
}




std::vector<PaymentListItem> PaymentService::listPayments() const {
    Statement query(database_.handle(),
        "SELECT p.id,p.receipt_number,p.paid_at,b.full_name,c.contract_number,p.amount_dzd,p.status "
        "FROM payments p JOIN contracts c ON c.id=p.contract_id "
        "JOIN beneficiaries b ON b.id=c.beneficiary_id "
        "ORDER BY p.paid_at DESC,p.id DESC");
    std::vector<PaymentListItem> result;
    while (query.row()) {
        result.push_back(PaymentListItem{
            query.integer(0), query.string(1), query.string(2), query.string(3),
            query.string(4), Money(query.integer(5)), query.string(6)
        });
    }
    return result;
}

std::vector<ObligationListItem> PaymentService::listObligations(ObligationKind kind) const {
    const char* table = kind == ObligationKind::DeferredDebt ? "deferred_debts" : "arrears";
    const char* targetType = kind == ObligationKind::DeferredDebt ? "deferred_debt" : "arrears";
    const std::string sql =
        std::string("SELECT o.id,o.contract_id,c.contract_number,b.full_name,o.original_amount_dzd,") +
        "COALESCE((SELECT SUM(a.amount_dzd) FROM payment_allocations a "
        "JOIN payments p ON p.id=a.payment_id WHERE a.target_type='" + targetType +
        "' AND a.target_id=o.id AND p.status='posted'),0),o.status "
        "FROM " + table + " o JOIN contracts c ON c.id=o.contract_id "
        "JOIN beneficiaries b ON b.id=o.beneficiary_id ORDER BY o.created_at DESC,o.id DESC";
    Statement query(database_.handle(), sql.c_str());
    std::vector<ObligationListItem> result;
    while (query.row()) {
        const auto original = query.integer(4);
        const auto settled = query.integer(5);
        result.push_back(ObligationListItem{
            query.integer(0), query.integer(1), query.string(2), query.string(3),
            Money(original), Money(settled), Money(original - settled), query.string(6)
        });
    }
    return result;
}

ObligationSettlementResult PaymentService::postObligationSettlement(
    ObligationKind kind, const ObligationSettlementRequest& request) {
    if (request.targetId <= 0) throw std::invalid_argument("Obligation ID must be positive");
    if (request.receiptNumber.empty()) throw std::invalid_argument("Receipt number is required");
    if (request.paidAt.empty()) throw std::invalid_argument("Payment date is required");
    if (request.amount.dinars() <= 0) throw std::invalid_argument("Settlement amount must be positive");

    const char* table = kind == ObligationKind::DeferredDebt ? "deferred_debts" : "arrears";
    const char* targetType = kind == ObligationKind::DeferredDebt ? "deferred_debt" : "arrears";
    sqlite3* db = database_.handle();
    database_.execute("BEGIN IMMEDIATE;");
    try {
                std::string(R"({"payment_id":)") + std::to_string(paymentId) +
        Statement obligation(db, query.c_str());
        obligation.bindInt(1, request.targetId);
        obligation.bindInt(2, request.targetId);
        if (!obligation.row()) throw std::invalid_argument("Debt or arrears record does not exist");
        const auto contractId = obligation.integer(0);
        const auto original = obligation.integer(1);
        const auto status = obligation.string(2);
        const auto alreadySettled = obligation.integer(3);
        const auto outstanding = original - alreadySettled;
        obligation.close();
        if (status != "open" || outstanding <= 0) throw std::invalid_argument("This obligation is not open");
        if (request.amount.dinars() > outstanding) throw std::invalid_argument("Settlement exceeds outstanding obligation balance");

        Statement payment(db, "INSERT INTO payments(receipt_number,contract_id,paid_at,amount_dzd,payment_method,notes) VALUES(?,?,?,?,?,?)");
        payment.bindText(1, request.receiptNumber);
        payment.bindInt(2, contractId);
        payment.bindText(3, request.paidAt);
        payment.bindInt(4, request.amount.dinars());
        payment.bindText(5, request.paymentMethod.empty() ? "cash" : request.paymentMethod);
        payment.bindText(6, request.notes);
        payment.done();
        const auto paymentId = sqlite3_last_insert_rowid(db);

        Statement allocation(db, "INSERT INTO payment_allocations(payment_id,target_type,target_id,amount_dzd) VALUES(?,?,?,?)");
        allocation.bindInt(1, paymentId);
        allocation.bindText(2, targetType);
        allocation.bindInt(3, request.targetId);
        allocation.bindInt(4, request.amount.dinars());
        allocation.done();

        const auto remaining = outstanding - request.amount.dinars();
        const std::string update = std::string("UPDATE ") + table + " SET status=? WHERE id=?";
        Statement statusUpdate(db, update.c_str());
        statusUpdate.bindText(1, remaining == 0 ? "settled" : "open");
        statusUpdate.bindInt(2, request.targetId);
        statusUpdate.done();

        insertAudit(db, targetType, request.targetId, "settlement_posted",
                std::string(R"({"payment_id":)") + std::to_string(paymentId) +
            ",\"amount_dzd\":" + std::to_string(request.amount.dinars()) +
            ",\"outstanding_after_dzd\":" + std::to_string(remaining) + "}", "Obligation settlement");
        insertAudit(db, "payment", paymentId, "posted",
            std::string("{\"target_type\":\"") + targetType +
            "\",\"target_id\":" + std::to_string(request.targetId) +
            ",\"amount_dzd\":" + std::to_string(request.amount.dinars()) + "}", "Obligation settlement");

        database_.execute("COMMIT;");
        return ObligationSettlementResult{paymentId, Money(remaining)};
    } catch (...) {
        try { database_.execute("ROLLBACK;"); } catch (...) {}
        throw;
    }
}


void PaymentService::reversePayment(std::int64_t paymentId, const std::string& reason) {
    if (paymentId <= 0) throw std::invalid_argument("Payment ID must be positive");
    if (reason.empty() || reason.find_first_not_of(" \\t\\r\\n") == std::string::npos)
        throw std::invalid_argument("A reversal reason is required");

    sqlite3* db = database_.handle();
    database_.execute("BEGIN IMMEDIATE;");
    try {
        Statement payment(db,
            "SELECT contract_id,amount_dzd,status FROM payments WHERE id=?");
        payment.bindInt(1, paymentId);
        if (!payment.row()) throw std::invalid_argument("Payment does not exist");
        const auto contractId = payment.integer(0);
        const auto amount = payment.integer(1);
        const auto status = payment.string(2);
        payment.close();
        if (status != "posted") throw std::invalid_argument("Payment is already reversed or is not posted");

        Statement allocation(db,
            "SELECT target_type,target_id,amount_dzd FROM payment_allocations WHERE payment_id=?");
        allocation.bindInt(1, paymentId);
        if (!allocation.row()) throw std::runtime_error("Posted payment has no allocation");
        const auto targetType = allocation.string(0);
        const auto targetId = allocation.integer(1);
        const auto allocatedAmount = allocation.integer(2);
        if (allocation.row()) throw std::runtime_error("Payment has multiple allocations; reversal requires a supported allocation ledger");
        allocation.close();
        if (allocatedAmount != amount) throw std::runtime_error("Payment allocation does not match the payment amount");

        // Reversing a shortfall-origin payment is allowed only after any later
        // settlements against the generated debt/arrears have themselves been reversed.
        Statement event(db,
                R"(,"shortfall_amount_dzd":)" + std::to_string(shortfall) + "}", reason);
            "FROM shortfall_events WHERE source_payment_id=? AND status='active'");
        event.bindInt(1, paymentId);
        const bool hasEvent = event.row();
        std::int64_t eventId = 0, sourceInstallmentId = 0, shortfall = 0, targetInstallmentId = 0;
        std::string treatment;
        if (hasEvent) {
            eventId = event.integer(0);
            sourceInstallmentId = event.integer(1);
            shortfall = event.integer(2);
            treatment = event.string(3);
            if (!event.isNull(4)) targetInstallmentId = event.integer(4);
        }
        event.close();

        if (hasEvent && treatment == "transfer_to_installment") {
            Statement target(db,
                "SELECT i.scheduled_amount_dzd + COALESCE((SELECT SUM(x.amount_dzd) FROM installment_adjustments x "
                "WHERE x.installment_id=i.id AND x.status='active' AND x.amount_dzd<0),0), "
                "COALESCE((SELECT SUM(a.amount_dzd) FROM payment_allocations a JOIN payments p ON p.id=a.payment_id "
                "WHERE a.target_type='installment' AND a.target_id=i.id AND p.status='posted'),0) "
                "FROM installments i WHERE i.id=?");
            target.bindInt(1, targetInstallmentId);
            if (!target.row()) throw std::runtime_error("Transferred-to installment no longer exists");
            const auto effectiveBeforeUndo = target.integer(0);
            const auto alreadyPaid = target.integer(1);
            if (alreadyPaid > effectiveBeforeUndo - shortfall)
                throw std::invalid_argument("Reverse payments on the destination installment first; its balance depends on this transfer");
        } else if (hasEvent && (treatment == "defer_as_debt" || treatment == "keep_as_arrears")) {
            const char* obligationTable = treatment == "defer_as_debt" ? "deferred_debts" : "arrears";
            const char* obligationType = treatment == "defer_as_debt" ? "deferred_debt" : "arrears";
            const std::string dependencySql =
                std::string(R"({"payment_id":)") + std::to_string(paymentId) +
                "WHERE a.target_type='") + obligationType +
                "' AND a.target_id=(SELECT id FROM " + obligationTable +
                " WHERE source_shortfall_event_id=?) AND p.status='posted'";
            Statement dependencies(db, dependencySql.c_str());
            dependencies.bindInt(1, eventId);
            if (!dependencies.row() || dependencies.integer(0) != 0)
                throw std::invalid_argument("Reverse settlements against this debt or arrears first");
        }

        Statement insertReversal(db,
            "INSERT INTO payment_reversals(payment_id,reason) VALUES(?,?)");
        insertReversal.bindInt(1, paymentId);
        insertReversal.bindText(2, reason);
        insertReversal.done();
        const auto reversalId = sqlite3_last_insert_rowid(db);

        Statement markPayment(db, "UPDATE payments SET status='reversed' WHERE id=? AND status='posted'");
        markPayment.bindInt(1, paymentId);
        markPayment.done();

        if (hasEvent) {
            Statement markEvent(db, "UPDATE shortfall_events SET status='reversed' WHERE id=? AND status='active'");
            markEvent.bindInt(1, eventId);
            markEvent.done();

            if (treatment == "transfer_to_installment") {
                Statement decreaseTarget(db, "UPDATE installments SET scheduled_amount_dzd=scheduled_amount_dzd-? WHERE id=?");
                decreaseTarget.bindInt(1, shortfall);
                decreaseTarget.bindInt(2, targetInstallmentId);
                decreaseTarget.done();
            }
            Statement reverseAdjustments(db,
                "UPDATE installment_adjustments SET status='reversed' WHERE shortfall_event_id=? AND status='active'");
            reverseAdjustments.bindInt(1, eventId);
            reverseAdjustments.done();

            if (treatment == "defer_as_debt") {
                Statement cancelDebt(db, "UPDATE deferred_debts SET status='cancelled' WHERE source_shortfall_event_id=?");
                cancelDebt.bindInt(1, eventId);
                cancelDebt.done();
            } else if (treatment == "keep_as_arrears") {
                Statement cancelArrears(db, "UPDATE arrears SET status='cancelled' WHERE source_shortfall_event_id=?");
                cancelArrears.bindInt(1, eventId);
                cancelArrears.done();
            }
            insertAudit(db, "shortfall_event", eventId, "reversed",
                std::string(R"({"payment_id":)") + std::to_string(paymentId) +
                R"(,"shortfall_amount_dzd":)" + std::to_string(shortfall) + "}", reason);
        }

        if (std::string(targetType) == "installment") {
            Statement recalc(db,
                "UPDATE installments SET "
                "paid_amount_dzd=COALESCE((SELECT SUM(a.amount_dzd) FROM payment_allocations a "
                "JOIN payments p ON p.id=a.payment_id WHERE a.target_type='installment' "
                "AND a.target_id=installments.id AND p.status='posted'),0), "
                "status=CASE WHEN COALESCE((SELECT SUM(a.amount_dzd) FROM payment_allocations a "
                "JOIN payments p ON p.id=a.payment_id WHERE a.target_type='installment' "
                "AND a.target_id=installments.id AND p.status='posted'),0)=0 THEN 'unpaid' "
                "WHEN COALESCE((SELECT SUM(a.amount_dzd) FROM payment_allocations a "
                "JOIN payments p ON p.id=a.payment_id WHERE a.target_type='installment' "
                "AND a.target_id=installments.id AND p.status='posted'),0) >= "
                "scheduled_amount_dzd + COALESCE((SELECT SUM(x.amount_dzd) FROM installment_adjustments x "
                "WHERE x.installment_id=installments.id AND x.status='active' AND x.amount_dzd<0),0) THEN 'paid' "
                "ELSE 'partial' END WHERE id=?");
            recalc.bindInt(1, targetId);
            recalc.done();
            if (hasEvent && treatment == "transfer_to_installment") {
                Statement recalcDestination(db,
                    "UPDATE installments SET "
                    "paid_amount_dzd=COALESCE((SELECT SUM(a.amount_dzd) FROM payment_allocations a "
                    "JOIN payments p ON p.id=a.payment_id WHERE a.target_type='installment' "
                    "AND a.target_id=installments.id AND p.status='posted'),0), "
                    "status=CASE WHEN COALESCE((SELECT SUM(a.amount_dzd) FROM payment_allocations a "
                    "JOIN payments p ON p.id=a.payment_id WHERE a.target_type='installment' "
                    "AND a.target_id=installments.id AND p.status='posted'),0)=0 THEN 'unpaid' "
                    "WHEN COALESCE((SELECT SUM(a.amount_dzd) FROM payment_allocations a "
                    "JOIN payments p ON p.id=a.payment_id WHERE a.target_type='installment' "
                    "AND a.target_id=installments.id AND p.status='posted'),0) >= "
                    "scheduled_amount_dzd + COALESCE((SELECT SUM(x.amount_dzd) FROM installment_adjustments x "
                    "WHERE x.installment_id=installments.id AND x.status='active' AND x.amount_dzd<0),0) THEN 'paid' "
                    "ELSE 'partial' END WHERE id=?");
                recalcDestination.bindInt(1, targetInstallmentId);
                recalcDestination.done();
            }
        } else {
            const char* table = std::string(targetType) == "deferred_debt" ? "deferred_debts" : "arrears";
            const std::string statusSql = std::string("UPDATE ") + table +
                " SET status=CASE WHEN status='cancelled' THEN status WHEN "
                "COALESCE((SELECT SUM(a.amount_dzd) FROM payment_allocations a JOIN payments p ON p.id=a.payment_id "
                "WHERE a.target_type=? AND a.target_id=? AND p.status='posted'),0) >= original_amount_dzd "
                "THEN 'settled' ELSE 'open' END WHERE id=?";
            Statement statusUpdate(db, statusSql.c_str());
            statusUpdate.bindText(1, targetType);
            statusUpdate.bindInt(2, targetId);
            statusUpdate.bindInt(3, targetId);
            statusUpdate.done();
        }

        insertAudit(db, "payment", paymentId, "reversed",
            std::string(R"({"amount_dzd":)") + std::to_string(amount) +
            R"(,"reversal_id":)" + std::to_string(reversalId) + "}", reason);
        database_.execute("COMMIT;");
    } catch (...) {
        try { database_.execute("ROLLBACK;"); } catch (...) {}
        throw;
    }
}

} // namespace taqsit
