#include "application/additional_payment_service.h"
#include "domain/additional_payment.h"

#include <sqlite3.h>
#include <stdexcept>
#include <string>
#include <vector>
#include <limits>

namespace taqsit { namespace {
class Stmt {
public:
    Stmt(sqlite3* db, const char* sql) : db_(db) { if (sqlite3_prepare_v2(db_, sql, -1, &s_, nullptr) != SQLITE_OK) fail("prepare"); }
    ~Stmt() { if (s_) sqlite3_finalize(s_); }
    void integer(int i, std::int64_t v) { if (sqlite3_bind_int64(s_, i, v) != SQLITE_OK) fail("bind"); }
    void text(int i, const std::string& v) { if (sqlite3_bind_text(s_, i, v.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK) fail("bind"); }
    bool row() { const int rc=sqlite3_step(s_); if(rc==SQLITE_ROW) return true; if(rc==SQLITE_DONE) return false; fail("step"); return false; }
    void done() { if(sqlite3_step(s_)!=SQLITE_DONE) fail("write"); }
    std::int64_t number(int i) const { return sqlite3_column_int64(s_,i); }
    std::string value(int i) const { const auto* p=sqlite3_column_text(s_,i); return p?reinterpret_cast<const char*>(p):""; }
private:
    [[noreturn]] void fail(const char* op) const { throw std::runtime_error(std::string("SQLite ")+op+" failed: "+sqlite3_errmsg(db_)); }
    sqlite3* db_; sqlite3_stmt* s_=nullptr;
};
const char* kOutstandingSql =
    "SELECT i.id, i.sequence_number, i.scheduled_amount_dzd + "
    "COALESCE((SELECT SUM(x.amount_dzd) FROM installment_adjustments x WHERE x.installment_id=i.id AND x.status='active' AND x.amount_dzd<0),0) - "
    "COALESCE((SELECT SUM(a.amount_dzd) FROM additional_payment_allocations a JOIN additional_payments p ON p.id=a.additional_payment_id WHERE a.installment_id=i.id AND p.status='posted'),0) - i.paid_amount_dzd "
    "FROM installments i WHERE i.contract_id=? AND i.status<>'cancelled' ORDER BY i.sequence_number";
}

std::int64_t AdditionalPaymentService::post(const AdditionalPaymentRequest& request) {
    if (request.contractId<=0 || request.receiptNumber.empty() || request.paidAt.empty() || request.amount.dinars()<=0)
        throw std::invalid_argument("Contract, receipt, date and positive amount are required");
    sqlite3* db=database_.handle();
    database_.execute("BEGIN IMMEDIATE;");
    try {
        {
            Stmt contract(db,"SELECT status FROM contracts WHERE id=?"); contract.integer(1,request.contractId);
            if(!contract.row() || contract.value(0)!="active") throw std::invalid_argument("Additional payment requires an active contract");
        }
        std::vector<std::int64_t> ids; std::vector<Money> outstanding; std::int64_t total=0;
        Stmt rows(db,kOutstandingSql); rows.integer(1,request.contractId);
        while(rows.row()) {
            const auto value=rows.number(2);
            if(value<0) throw std::runtime_error("Installment has an invalid negative balance");
            if(value>0) {
                ids.push_back(rows.number(0)); outstanding.emplace_back(value);
                if(value>std::numeric_limits<std::int64_t>::max()-total) throw std::overflow_error("Contract balance overflow");
                total+=value;
            }
        }
        if(request.amount.dinars()>total) throw std::invalid_argument("Additional payment exceeds the contract outstanding balance");
        const char* treatment=request.treatment==AdditionalPaymentTreatment::ReduceInstallments ? "reduce_installments" : "reduce_contract_balance_only";
        Stmt insert(db,"INSERT INTO additional_payments(receipt_number,contract_id,paid_at,amount_dzd,payment_method,notes,treatment) VALUES(?,?,?,?,?,?,?)");
        insert.text(1,request.receiptNumber); insert.integer(2,request.contractId); insert.text(3,request.paidAt);
        insert.integer(4,request.amount.dinars()); insert.text(5,request.paymentMethod); insert.text(6,request.notes); insert.text(7,treatment); insert.done();
        const auto paymentId=sqlite3_last_insert_rowid(db);
        if(request.treatment==AdditionalPaymentTreatment::ReduceInstallments) {
            const auto allocations=distributeAdditionalPayment(request.amount,outstanding);
            for(std::size_t i=0;i<allocations.size();++i) if(allocations[i].dinars()>0) {
                Stmt allocation(db,"INSERT INTO additional_payment_allocations(additional_payment_id,installment_id,amount_dzd) VALUES(?,?,?)");
                allocation.integer(1,paymentId); allocation.integer(2,ids[i]); allocation.integer(3,allocations[i].dinars()); allocation.done();
            }
        }
        database_.execute("COMMIT;"); return paymentId;
    } catch(...) { try{database_.execute("ROLLBACK;");}catch(...){} throw; }
}

void AdditionalPaymentService::reverse(std::int64_t paymentId,const std::string& reason) {
    if(paymentId<=0 || reason.empty()) throw std::invalid_argument("Payment ID and reversal reason are required");
    sqlite3* db=database_.handle(); database_.execute("BEGIN IMMEDIATE;");
    try {
        Stmt update(db,"UPDATE additional_payments SET status='reversed' WHERE id=? AND status='posted'"); update.integer(1,paymentId); update.done();
        if(sqlite3_changes(db)!=1) throw std::invalid_argument("Posted additional payment does not exist");
        Stmt audit(db,"INSERT INTO audit_log(entity_type,entity_id,action,after_json,reason) VALUES('additional_payment',?,'reversed',?,?)");
        audit.integer(1,paymentId); audit.text(2,"{\"status\":\"reversed\"}"); audit.text(3,reason); audit.done();
        database_.execute("COMMIT;");
    } catch(...) { try{database_.execute("ROLLBACK;");}catch(...){} throw; }
}

std::vector<AdditionalPaymentRecord> AdditionalPaymentService::listForContract(std::int64_t contractId) const {
    if(contractId<=0) throw std::invalid_argument("Contract ID must be positive");
    Stmt query(database_.handle(),"SELECT id,contract_id,receipt_number,paid_at,amount_dzd,treatment,status FROM additional_payments WHERE contract_id=? ORDER BY id DESC");
    query.integer(1,contractId); std::vector<AdditionalPaymentRecord> result;
    while(query.row()) result.push_back({query.number(0),query.number(1),query.value(2),query.value(3),Money(query.number(4)),query.value(5),query.value(6)});
    return result;
}
} // namespace taqsit