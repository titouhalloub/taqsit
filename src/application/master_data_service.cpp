#include "application/master_data_service.h"

#include "domain/installment_schedule.h"
#include "domain/interest.h"

#include <sqlite3.h>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>

namespace taqsit {
namespace {

class Stmt {
public:
    Stmt(sqlite3* db, const std::string& sql) : db_(db) {
        if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt_, nullptr) != SQLITE_OK) fail("prepare");
    }
    ~Stmt() { if (stmt_) sqlite3_finalize(stmt_); }
    void close() { if (stmt_) { sqlite3_finalize(stmt_); stmt_=nullptr; } }
    void integer(int i, std::int64_t v) { if (sqlite3_bind_int64(stmt_, i, v) != SQLITE_OK) fail("bind"); }
    void text(int i, const std::string& v) { if (sqlite3_bind_text(stmt_, i, v.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK) fail("bind"); }
    bool row() {
        const int rc=sqlite3_step(stmt_);
        if(rc==SQLITE_ROW) return true;
        if(rc==SQLITE_DONE) return false;
        fail("step");
        return false;
    }
    void done() { if(sqlite3_step(stmt_)!=SQLITE_DONE) fail("write"); }
    std::int64_t number(int i) const { return sqlite3_column_int64(stmt_,i); }
    std::string value(int i) const {
        const auto* p=sqlite3_column_text(stmt_,i);
        return p ? reinterpret_cast<const char*>(p) : "";
    }
private:
    [[noreturn]] void fail(const char* action) const {
        throw std::runtime_error(std::string("SQLite ") + action + " failed: " + sqlite3_errmsg(db_));
    }
    sqlite3* db_;
    sqlite3_stmt* stmt_=nullptr;
};

std::string numbered(const char* prefix, std::int64_t value) {
    std::ostringstream out;
    out << prefix << '-' << std::setw(6) << std::setfill('0') << value;
    return out.str();
}

std::string jsonQuote(const std::string& value) {
    std::string result = "\"";
    for (const char ch : value) {
        if (ch == '\\' || ch == '"') result += '\\';
        if (ch == '\n') { result += "\\n"; continue; }
        if (ch == '\r') { result += "\\r"; continue; }
        result += ch;
    }
    result += '"';
    return result;
}

std::string dateString(Date d) {
    std::ostringstream out;
    out << std::setw(4) << std::setfill('0') << d.year << '-'
        << std::setw(2) << d.month << '-' << std::setw(2) << d.day;
    return out.str();
}

void audit(sqlite3* db, const char* type, std::int64_t id, const char* action,
           const std::string& after, const std::string& reason) {
    Stmt s(db,"INSERT INTO audit_log(entity_type,entity_id,action,after_json,reason) VALUES(?,?,?,?,?)");
    s.text(1,type); s.integer(2,id); s.text(3,action); s.text(4,after); s.text(5,reason); s.done();
}

} // namespace

BeneficiaryRecord BeneficiaryService::create(const NewBeneficiary& request) {
    if (request.fullName.empty()) throw std::invalid_argument("Beneficiary name is required");
    if (request.registeredAt.empty()) throw std::invalid_argument("Registration date is required");
    sqlite3* db=database_.handle();
    database_.execute("BEGIN IMMEDIATE;");
    try {
        std::int64_t limit=1000;
        Stmt setting(db,"SELECT value FROM settings WHERE key='active_beneficiary_limit'");
        if(setting.row()) {
            try { limit=std::stoll(setting.value(0)); }
            catch (...) { throw std::runtime_error("Active beneficiary limit setting is invalid"); }
        }
        setting.close();
        Stmt count(db,"SELECT COUNT(*) FROM beneficiaries WHERE status='active'");
        count.row();
        const auto activeCount=count.number(0);
        count.close();
        if(activeCount>=limit) throw std::invalid_argument("Active beneficiary limit has been reached");

        Stmt next(db,"SELECT COALESCE(MAX(id),0)+1 FROM beneficiaries");
        next.row();
        const auto id=next.number(0);
        next.close();
        const auto number=numbered("B",id);
        Stmt insert(db,"INSERT INTO beneficiaries(id,beneficiary_number,full_name,phone,address,registered_at) VALUES(?,?,?,?,?,?)");
        insert.integer(1,id); insert.text(2,number); insert.text(3,request.fullName);
        insert.text(4,request.phone); insert.text(5,request.address); insert.text(6,request.registeredAt);
        insert.done();
        audit(db,"beneficiary",id,"created",
            std::string("{\"beneficiary_number\":\"")+number+"\"}","Beneficiary created");
        database_.execute("COMMIT;");
        return BeneficiaryRecord{id,number};
    } catch (...) {
        try { database_.execute("ROLLBACK;"); } catch (...) {}
        throw;
    }
}


std::vector<BeneficiaryListItem> BeneficiaryService::list() const {
    sqlite3* db = database_.handle();
    Stmt query(db, "SELECT id, beneficiary_number, full_name, COALESCE(phone,''), COALESCE(address,''), status FROM beneficiaries ORDER BY id DESC");
    std::vector<BeneficiaryListItem> result;
    while (query.row()) {
        result.push_back(BeneficiaryListItem{
            query.number(0), query.value(1), query.value(2),
            query.value(3), query.value(4), query.value(5)
        });
    }
    return result;
}

void BeneficiaryService::update(std::int64_t beneficiaryId, const std::string& fullName,
                                  const std::string& phone, const std::string& address) {
    if (beneficiaryId <= 0) throw std::invalid_argument("Beneficiary ID must be positive");
    if (fullName.empty()) throw std::invalid_argument("Beneficiary name is required");
    sqlite3* db = database_.handle();
    database_.execute("BEGIN IMMEDIATE;");
    try {
        Stmt before(db, "SELECT full_name, COALESCE(phone,''), COALESCE(address,'') FROM beneficiaries WHERE id=?");
        before.integer(1, beneficiaryId);
        if (!before.row()) throw std::invalid_argument("Beneficiary does not exist");
        const auto oldName = before.value(0);
        const auto oldPhone = before.value(1);
        const auto oldAddress = before.value(2);
        before.close();

        Stmt update(db, "UPDATE beneficiaries SET full_name=?, phone=?, address=?, updated_at=CURRENT_TIMESTAMP WHERE id=?");
        update.text(1, fullName); update.text(2, phone); update.text(3, address); update.integer(4, beneficiaryId);
        update.done();
        audit(db, "beneficiary", beneficiaryId, "updated",
            std::string("{\"before\":{\"full_name\":") + jsonQuote(oldName) +
            ",\"phone\":" + jsonQuote(oldPhone) + ",\"address\":" + jsonQuote(oldAddress) +
            "},\"after\":{\"full_name\":" + jsonQuote(fullName) +
            ",\"phone\":" + jsonQuote(phone) + ",\"address\":" + jsonQuote(address) + "}}",
            "Beneficiary details corrected");
        database_.execute("COMMIT;");
    } catch (...) {
        try { database_.execute("ROLLBACK;"); } catch (...) {}
        throw;
    }
}

void BeneficiaryService::close(std::int64_t beneficiaryId, const std::string& reason) {
    if(beneficiaryId<=0) throw std::invalid_argument("Beneficiary ID must be positive");
    if(reason.empty()) throw std::invalid_argument("A reason is required to close a beneficiary");
    sqlite3* db=database_.handle();
    database_.execute("BEGIN IMMEDIATE;");
    try {
        Stmt update(db,"UPDATE beneficiaries SET status='closed',updated_at=CURRENT_TIMESTAMP WHERE id=? AND status='active'");
        update.integer(1,beneficiaryId); update.done();
        if(sqlite3_changes(db)!=1) throw std::invalid_argument("Active beneficiary does not exist");
        audit(db,"beneficiary",beneficiaryId,"closed","{\"status\":\"closed\"}",reason);
        database_.execute("COMMIT;");
    } catch (...) {
        try { database_.execute("ROLLBACK;"); } catch (...) {}
        throw;
    }
}

void BeneficiaryService::setActiveLimit(std::int64_t limit) {
    if(limit<=0) throw std::invalid_argument("Active beneficiary limit must be positive");
    sqlite3* db=database_.handle();
    database_.execute("BEGIN IMMEDIATE;");
    try {
        Stmt s(db,"INSERT INTO settings(key,value,updated_at) VALUES('active_beneficiary_limit',?,CURRENT_TIMESTAMP) ON CONFLICT(key) DO UPDATE SET value=excluded.value,updated_at=CURRENT_TIMESTAMP");
        s.text(1,std::to_string(limit)); s.done();
        audit(db,"setting",1,"active_beneficiary_limit_changed",
            std::string("{\"value\":")+std::to_string(limit)+"}","Active beneficiary limit changed");
        database_.execute("COMMIT;");
    } catch (...) {
        try { database_.execute("ROLLBACK;"); } catch (...) {}
        throw;
    }
}

ContractRecord ContractService::create(const NewContract& request) {
    if(request.beneficiaryId<=0) throw std::invalid_argument("Beneficiary ID must be positive");
    Money contractTotal = request.totalPrice;
    std::string itemDescription = request.itemDescription;
    if (!request.items.empty()) {
        contractTotal = Money(0);
        itemDescription.clear();
        for (const auto& item : request.items) {
            if (item.description.empty() || item.originalPrice.dinars() <= 0)
                throw std::invalid_argument("Each contract item requires a description and positive original price");
            const Money salePrice = calculateInstallmentSalePrice(item.originalPrice, item.interestRateBasisPoints);
            contractTotal = contractTotal + salePrice;
            if (!itemDescription.empty()) itemDescription += "، ";
            itemDescription += item.description;
        }
    }
    if(itemDescription.empty()) throw std::invalid_argument("Item description is required");
    if(contractTotal.dinars()<=0 || request.downPayment.dinars()<0 ||
       request.downPayment>contractTotal) throw std::invalid_argument("Contract price or down payment is invalid");
    if(request.installmentCount<=0) throw std::invalid_argument("Installment count must be positive");
    if(!request.firstDueDate.isValid()) throw std::invalid_argument("First due date is invalid");

    const Money financed=contractTotal-request.downPayment;
    const auto schedule=buildInstallmentSchedule(financed,request.installmentCount,request.firstDueDate);
    sqlite3* db=database_.handle();
    database_.execute("BEGIN IMMEDIATE;");
    try {
        Stmt beneficiary(db,"SELECT status FROM beneficiaries WHERE id=?");
        beneficiary.integer(1,request.beneficiaryId);
        if(!beneficiary.row() || beneficiary.value(0)!="active")
            throw std::invalid_argument("Contract requires an active beneficiary");
        beneficiary.close();

        Stmt next(db,"SELECT COALESCE(MAX(id),0)+1 FROM contracts");
        next.row();
        const auto nextId=next.number(0);
        next.close();
        const auto number=numbered("C",nextId);
        const auto nominal=financed.dinars()/request.installmentCount;
        Stmt insert(db,
            "INSERT INTO contracts(id,contract_number,beneficiary_id,item_description,total_price_dzd,down_payment_dzd,financed_balance_dzd,installment_count,installment_amount_dzd,first_due_date,status) VALUES(?,?,?,?,?,?,?,?,?,?,?)");
        insert.integer(1,nextId); insert.text(2,number); insert.integer(3,request.beneficiaryId);
        insert.text(4,itemDescription); insert.integer(5,contractTotal.dinars());
        insert.integer(6,request.downPayment.dinars()); insert.integer(7,financed.dinars());
        insert.integer(8,request.installmentCount); insert.integer(9,nominal);
        insert.text(10,dateString(request.firstDueDate)); insert.text(11,financed.dinars()==0 ? "completed" : "active"); insert.done();
        for (std::size_t index = 0; index < request.items.size(); ++index) {
            const auto& item = request.items[index];
            const Money interest = calculateInstallmentInterest(item.originalPrice, item.interestRateBasisPoints);
            const Money salePrice = item.originalPrice + interest;
            Stmt line(db, "INSERT INTO contract_items(contract_id,line_number,description,original_price_dzd,interest_rate_basis_points,interest_amount_dzd,sale_price_dzd,is_legacy) VALUES(?,?,?,?,?,?,?,0)");
            line.integer(1, nextId); line.integer(2, static_cast<std::int64_t>(index + 1));
            line.text(3, item.description); line.integer(4, item.originalPrice.dinars());
            line.integer(5, item.interestRateBasisPoints); line.integer(6, interest.dinars());
            line.integer(7, salePrice.dinars()); line.done();
        }
        if (request.items.empty()) {
            Stmt legacy(db, "INSERT INTO contract_items(contract_id,line_number,description,original_price_dzd,interest_rate_basis_points,interest_amount_dzd,sale_price_dzd,is_legacy) VALUES(?,1,?,?,0,0,?,1)");
            legacy.integer(1, nextId); legacy.text(2, itemDescription);
            legacy.integer(3, contractTotal.dinars()); legacy.integer(4, contractTotal.dinars()); legacy.done();
        }
        for(const auto& item:schedule) {
            Stmt installment(db,"INSERT INTO installments(contract_id,sequence_number,due_date,scheduled_amount_dzd,status) VALUES(?,?,?,?,?)");
            installment.integer(1,nextId); installment.integer(2,item.sequenceNumber);
            installment.text(3,dateString(item.dueDate)); installment.integer(4,item.scheduledAmount.dinars());
            installment.text(5,item.scheduledAmount.dinars()==0 ? "paid" : "unpaid");
            installment.done();
        }
        audit(db,"contract",nextId,"created",
            std::string("{\"contract_number\":\"")+number+"\",\"financed_balance_dzd\":"+std::to_string(financed.dinars())+"}","Contract created");
        database_.execute("COMMIT;");
        return ContractRecord{nextId,number,financed,request.installmentCount};
    } catch (...) {
        try { database_.execute("ROLLBACK;"); } catch (...) {}
        throw;
    }
}


void ContractService::update(std::int64_t contractId, const NewContract& request) {
    if (contractId <= 0) throw std::invalid_argument("Contract ID must be positive");
    if (request.beneficiaryId <= 0) throw std::invalid_argument("Beneficiary ID must be positive");

    Money contractTotal = request.totalPrice;
    std::string itemDescription = request.itemDescription;
    std::vector<Money> salePrices;
    if (!request.items.empty()) {
        contractTotal = Money(0);
        itemDescription.clear();
        for (const auto& item : request.items) {
            if (item.description.empty() || item.originalPrice.dinars() <= 0)
                throw std::invalid_argument("Each contract item requires a description and positive original price");
            const Money salePrice = calculateInstallmentSalePrice(item.originalPrice, item.interestRateBasisPoints);
            salePrices.push_back(salePrice);
            contractTotal = contractTotal + salePrice;
            if (!itemDescription.empty()) itemDescription += "، ";
            itemDescription += item.description;
        }
    }
    if (itemDescription.empty()) throw std::invalid_argument("Item description is required");
    if (contractTotal.dinars() <= 0 || request.downPayment.dinars() < 0 ||
        request.downPayment > contractTotal) throw std::invalid_argument("Contract price or down payment is invalid");
    if (request.installmentCount <= 0) throw std::invalid_argument("Installment count must be positive");
    if (!request.firstDueDate.isValid()) throw std::invalid_argument("First due date is invalid");

    sqlite3* db = database_.handle();
    database_.execute("BEGIN IMMEDIATE;");
    try {
        Stmt current(db, "SELECT beneficiary_id,total_price_dzd,down_payment_dzd,installment_count,first_due_date,status FROM contracts WHERE id=?");
        current.integer(1, contractId);
        if (!current.row()) throw std::invalid_argument("Contract does not exist");
        const auto oldBeneficiary = current.number(0);
        const auto oldTotal = current.number(1);
        const auto oldDown = current.number(2);
        const auto oldCount = static_cast<int>(current.number(3));
        const auto oldDueDate = current.value(4);
        const auto oldStatus = current.value(5);
        current.close();
        if (oldStatus == "cancelled") throw std::invalid_argument("Cancelled contracts cannot be edited");
        if (oldBeneficiary != request.beneficiaryId)
            throw std::invalid_argument("A contract cannot be reassigned to another beneficiary");

        struct OldItem {
            std::string description;
            std::int64_t originalPrice;
            std::int64_t rate;
            std::int64_t interest;
            std::int64_t salePrice;
        };
        std::vector<OldItem> oldItems;
        Stmt itemQuery(db, "SELECT description,original_price_dzd,interest_rate_basis_points,interest_amount_dzd,sale_price_dzd FROM contract_items WHERE contract_id=? ORDER BY line_number");
        itemQuery.integer(1, contractId);
        while (itemQuery.row()) oldItems.push_back({itemQuery.value(0), itemQuery.number(1), itemQuery.number(2), itemQuery.number(3), itemQuery.number(4)});
        itemQuery.close();

        const auto firstDue = dateString(request.firstDueDate);
        const auto movementCount = database_.scalarInt(
            "SELECT (SELECT COUNT(*) FROM payments WHERE contract_id=" + std::to_string(contractId) + ")"
            " + (SELECT COUNT(*) FROM additional_payments WHERE contract_id=" + std::to_string(contractId) + ")"
            " + (SELECT COUNT(*) FROM shortfall_events e JOIN installments i ON i.id=e.source_installment_id WHERE i.contract_id=" + std::to_string(contractId) + ")"
            " + (SELECT COUNT(*) FROM installment_adjustments a JOIN installments i ON i.id=a.installment_id WHERE i.contract_id=" + std::to_string(contractId) + ")"
            " + (SELECT COUNT(*) FROM installments WHERE contract_id=" + std::to_string(contractId) + " AND paid_amount_dzd>0);");

        const Money financed = contractTotal - request.downPayment;
        if (movementCount > 0) {
            if (contractTotal.dinars() != oldTotal || request.downPayment.dinars() != oldDown ||
                request.installmentCount != oldCount || firstDue != oldDueDate ||
                request.items.size() != oldItems.size())
                throw std::invalid_argument("This contract already has financial movements. Only item descriptions can be corrected; amounts, installments and dates are locked.");

            for (std::size_t i = 0; i < request.items.size(); ++i) {
                const auto& item = request.items[i];
                const auto interest = calculateInstallmentInterest(item.originalPrice, item.interestRateBasisPoints);
                const auto sale = item.originalPrice + interest;
                if (item.originalPrice.dinars() != oldItems[i].originalPrice ||
                    item.interestRateBasisPoints != oldItems[i].rate ||
                    interest.dinars() != oldItems[i].interest || sale.dinars() != oldItems[i].salePrice)
                    throw std::invalid_argument("This contract already has financial movements. Only item descriptions can be corrected.");
                Stmt updateItem(db, "UPDATE contract_items SET description=? WHERE contract_id=? AND line_number=?");
                updateItem.text(1, item.description); updateItem.integer(2, contractId);
                updateItem.integer(3, static_cast<std::int64_t>(i + 1)); updateItem.done();
            }
            Stmt updateContract(db, "UPDATE contracts SET item_description=?,updated_at=CURRENT_TIMESTAMP WHERE id=?");
            updateContract.text(1, itemDescription); updateContract.integer(2, contractId); updateContract.done();
        } else {
            const auto schedule = buildInstallmentSchedule(financed, request.installmentCount, request.firstDueDate);
            Stmt updateContract(db,
                "UPDATE contracts SET item_description=?,total_price_dzd=?,down_payment_dzd=?,financed_balance_dzd=?,"
                "installment_count=?,installment_amount_dzd=?,first_due_date=?,status=?,updated_at=CURRENT_TIMESTAMP WHERE id=?");
            updateContract.text(1, itemDescription); updateContract.integer(2, contractTotal.dinars());
            updateContract.integer(3, request.downPayment.dinars()); updateContract.integer(4, financed.dinars());
            updateContract.integer(5, request.installmentCount);
            updateContract.integer(6, financed.dinars() / request.installmentCount);
            updateContract.text(7, firstDue); updateContract.text(8, financed.dinars() == 0 ? "completed" : "active");
            updateContract.integer(9, contractId); updateContract.done();

            Stmt deleteInstallments(db, "DELETE FROM installments WHERE contract_id=?");
            deleteInstallments.integer(1, contractId); deleteInstallments.done();
            Stmt deleteItems(db, "DELETE FROM contract_items WHERE contract_id=?");
            deleteItems.integer(1, contractId); deleteItems.done();
            if (request.items.empty()) {
                Stmt legacy(db, "INSERT INTO contract_items(contract_id,line_number,description,original_price_dzd,interest_rate_basis_points,interest_amount_dzd,sale_price_dzd,is_legacy) VALUES(?,1,?,?,0,0,?,1)");
                legacy.integer(1, contractId); legacy.text(2, itemDescription);
                legacy.integer(3, contractTotal.dinars()); legacy.integer(4, contractTotal.dinars()); legacy.done();
            } else {
                for (std::size_t i = 0; i < request.items.size(); ++i) {
                    const auto& item = request.items[i];
                    const auto interest = calculateInstallmentInterest(item.originalPrice, item.interestRateBasisPoints);
                    Stmt line(db, "INSERT INTO contract_items(contract_id,line_number,description,original_price_dzd,interest_rate_basis_points,interest_amount_dzd,sale_price_dzd,is_legacy) VALUES(?,?,?,?,?,?,?,0)");
                    line.integer(1, contractId); line.integer(2, static_cast<std::int64_t>(i + 1));
                    line.text(3, item.description); line.integer(4, item.originalPrice.dinars());
                    line.integer(5, item.interestRateBasisPoints); line.integer(6, interest.dinars());
                    line.integer(7, salePrices[i].dinars()); line.done();
                }
            }
            for (const auto& installment : schedule) {
                Stmt insert(db, "INSERT INTO installments(contract_id,sequence_number,due_date,scheduled_amount_dzd,status) VALUES(?,?,?,?,?)");
                insert.integer(1, contractId); insert.integer(2, installment.sequenceNumber);
                insert.text(3, dateString(installment.dueDate)); insert.integer(4, installment.scheduledAmount.dinars());
                insert.text(5, installment.scheduledAmount.dinars() == 0 ? "paid" : "unpaid"); insert.done();
            }
        }

        audit(db, "contract", contractId, "updated",
            std::string("{\"item_description\":") + jsonQuote(itemDescription) +
            ",\"total_price_dzd\":" + std::to_string(contractTotal.dinars()) +
            ",\"down_payment_dzd\":" + std::to_string(request.downPayment.dinars()) +
            ",\"installment_count\":" + std::to_string(request.installmentCount) +
            ",\"first_due_date\":" + jsonQuote(firstDue) + "}",
            movementCount > 0 ? "Contract descriptions corrected; financial history preserved" : "Contract terms corrected");
        database_.execute("COMMIT;");
    } catch (...) {
        try { database_.execute("ROLLBACK;"); } catch (...) {}
        throw;
    }
}

std::vector<ContractListItem> ContractService::listForBeneficiary(std::int64_t beneficiaryId) const {
    if (beneficiaryId <= 0) throw std::invalid_argument("Beneficiary ID must be positive");
    Stmt query(database_.handle(),
        "SELECT id, contract_number, item_description, total_price_dzd, down_payment_dzd, "
        "financed_balance_dzd, installment_count, status FROM contracts "
        "WHERE beneficiary_id=? ORDER BY id DESC");
    query.integer(1, beneficiaryId);
    std::vector<ContractListItem> result;
    while (query.row()) {
        result.push_back(ContractListItem{
            query.number(0), query.value(1), query.value(2),
            Money(query.number(3)), Money(query.number(4)), Money(query.number(5)),
            static_cast<int>(query.number(6)), query.value(7)
        });
    }
    return result;
}

std::vector<InstallmentListItem> ContractService::listInstallments(std::int64_t contractId) const {
    if (contractId <= 0) throw std::invalid_argument("Contract ID must be positive");
    Stmt query(database_.handle(),
        "SELECT i.id, i.sequence_number, i.due_date, "
        "i.scheduled_amount_dzd + COALESCE((SELECT SUM(a.amount_dzd) FROM installment_adjustments a "
        "WHERE a.installment_id=i.id AND a.status='active' AND a.amount_dzd<0),0) - "
        "COALESCE((SELECT SUM(x.amount_dzd) FROM additional_payment_allocations x JOIN additional_payments p ON p.id=x.additional_payment_id "
        "WHERE x.installment_id=i.id AND p.status='posted'),0), "
        "i.paid_amount_dzd, i.status FROM installments i WHERE i.contract_id=? ORDER BY i.sequence_number"
        );
    query.integer(1, contractId);
    std::vector<InstallmentListItem> result;
    while (query.row()) {
        result.push_back(InstallmentListItem{
            query.number(0), static_cast<int>(query.number(1)), query.value(2),
            Money(query.number(3)), Money(query.number(4)), query.value(5)
        });
    }
    return result;
}

} // namespace taqsit
