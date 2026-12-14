#include "storage/database.h"

#include <stdexcept>
#include <string>
#include <cstdio>
#include <chrono>

namespace taqsit {
namespace {

const char* kInitialSchema = R"SQL(
CREATE TABLE app_meta (
    key TEXT PRIMARY KEY NOT NULL,
    value TEXT NOT NULL
);

CREATE TABLE settings (
    key TEXT PRIMARY KEY NOT NULL,
    value TEXT NOT NULL,
    updated_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE beneficiaries (
    id INTEGER PRIMARY KEY,
    beneficiary_number TEXT NOT NULL UNIQUE,
    full_name TEXT NOT NULL CHECK(length(trim(full_name)) > 0),
    phone TEXT,
    address TEXT,
    registered_at TEXT NOT NULL,
    status TEXT NOT NULL DEFAULT 'active' CHECK(status IN ('active','closed')),
    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE contracts (
    id INTEGER PRIMARY KEY,
    contract_number TEXT NOT NULL UNIQUE,
    beneficiary_id INTEGER NOT NULL REFERENCES beneficiaries(id),
    item_description TEXT NOT NULL,
    total_price_dzd INTEGER NOT NULL CHECK(total_price_dzd >= 0),
    down_payment_dzd INTEGER NOT NULL CHECK(down_payment_dzd >= 0),
    financed_balance_dzd INTEGER NOT NULL CHECK(financed_balance_dzd >= 0),
    installment_count INTEGER NOT NULL CHECK(installment_count > 0),
    installment_amount_dzd INTEGER NOT NULL CHECK(installment_amount_dzd >= 0),
    first_due_date TEXT NOT NULL,
    status TEXT NOT NULL DEFAULT 'active' CHECK(status IN ('active','completed','cancelled')),
    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
    CHECK(total_price_dzd = down_payment_dzd + financed_balance_dzd)
);

CREATE TABLE installments (
    id INTEGER PRIMARY KEY,
    contract_id INTEGER NOT NULL REFERENCES contracts(id),
    sequence_number INTEGER NOT NULL CHECK(sequence_number > 0),
    due_date TEXT NOT NULL,
    scheduled_amount_dzd INTEGER NOT NULL CHECK(scheduled_amount_dzd >= 0),
    paid_amount_dzd INTEGER NOT NULL DEFAULT 0 CHECK(paid_amount_dzd >= 0),
    status TEXT NOT NULL DEFAULT 'unpaid' CHECK(status IN ('unpaid','partial','paid','cancelled')),
    UNIQUE(contract_id, sequence_number),
    CHECK(paid_amount_dzd <= scheduled_amount_dzd)
);

CREATE TABLE payments (
    id INTEGER PRIMARY KEY,
    receipt_number TEXT NOT NULL UNIQUE,
    contract_id INTEGER NOT NULL REFERENCES contracts(id),
    paid_at TEXT NOT NULL,
    amount_dzd INTEGER NOT NULL CHECK(amount_dzd > 0),
    payment_method TEXT NOT NULL DEFAULT 'cash',
    notes TEXT,
    status TEXT NOT NULL DEFAULT 'posted' CHECK(status IN ('posted','reversed')),
    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE deferred_debts (
    id INTEGER PRIMARY KEY,
    beneficiary_id INTEGER NOT NULL REFERENCES beneficiaries(id),
    contract_id INTEGER NOT NULL REFERENCES contracts(id),
    source_shortfall_event_id INTEGER NOT NULL UNIQUE REFERENCES shortfall_events(id),
    original_amount_dzd INTEGER NOT NULL CHECK(original_amount_dzd > 0),
    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
    status TEXT NOT NULL DEFAULT 'open' CHECK(status IN ('open','settled','cancelled'))
);

CREATE TABLE arrears (
    id INTEGER PRIMARY KEY,
    beneficiary_id INTEGER NOT NULL REFERENCES beneficiaries(id),
    contract_id INTEGER NOT NULL REFERENCES contracts(id),
    source_shortfall_event_id INTEGER NOT NULL UNIQUE,
    original_amount_dzd INTEGER NOT NULL CHECK(original_amount_dzd > 0),
    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
    status TEXT NOT NULL DEFAULT 'open' CHECK(status IN ('open','settled','cancelled'))
);

CREATE TABLE shortfall_events (
    id INTEGER PRIMARY KEY,
    source_installment_id INTEGER NOT NULL REFERENCES installments(id),
    source_payment_id INTEGER NOT NULL UNIQUE REFERENCES payments(id),
    shortfall_amount_dzd INTEGER NOT NULL CHECK(shortfall_amount_dzd > 0),
    treatment TEXT NOT NULL CHECK(treatment IN ('transfer_to_installment','defer_as_debt','keep_as_arrears')),
    target_installment_id INTEGER REFERENCES installments(id),
    status TEXT NOT NULL DEFAULT 'active' CHECK(status IN ('active','reversed')),
    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
    CHECK(
        (treatment = 'transfer_to_installment' AND target_installment_id IS NOT NULL
            AND target_installment_id <> source_installment_id)
        OR
        (treatment IN ('defer_as_debt','keep_as_arrears') AND target_installment_id IS NULL)
    )
);

CREATE TABLE payment_allocations (
    id INTEGER PRIMARY KEY,
    payment_id INTEGER NOT NULL REFERENCES payments(id),
    target_type TEXT NOT NULL CHECK(target_type IN ('installment','deferred_debt','arrears')),
    target_id INTEGER NOT NULL CHECK(target_id > 0),
    amount_dzd INTEGER NOT NULL CHECK(amount_dzd > 0),
    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE audit_log (
    id INTEGER PRIMARY KEY,
    entity_type TEXT NOT NULL,
    entity_id INTEGER NOT NULL,
    action TEXT NOT NULL,
    before_json TEXT,
    after_json TEXT,
    reason TEXT,
    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE INDEX idx_contracts_beneficiary ON contracts(beneficiary_id);
CREATE INDEX idx_installments_due_date ON installments(due_date);
CREATE INDEX idx_payments_contract_date ON payments(contract_id, paid_at);
CREATE INDEX idx_allocations_target ON payment_allocations(target_type, target_id);
CREATE INDEX idx_shortfall_source_installment ON shortfall_events(source_installment_id);
CREATE INDEX idx_debts_contract ON deferred_debts(contract_id, status);
CREATE INDEX idx_arrears_contract ON arrears(contract_id, status);

CREATE TRIGGER validate_allocation_target_insert
BEFORE INSERT ON payment_allocations
BEGIN
    SELECT CASE
        WHEN NEW.target_type = 'installment' AND NOT EXISTS (
            SELECT 1 FROM installments i
            JOIN payments p ON p.id = NEW.payment_id
            WHERE i.id = NEW.target_id AND i.contract_id = p.contract_id
        ) THEN RAISE(ABORT, 'allocation installment target is invalid')
        WHEN NEW.target_type = 'deferred_debt' AND NOT EXISTS (
            SELECT 1 FROM deferred_debts d
            JOIN payments p ON p.id = NEW.payment_id
            WHERE d.id = NEW.target_id AND d.contract_id = p.contract_id
        ) THEN RAISE(ABORT, 'allocation deferred debt target is invalid')
        WHEN NEW.target_type = 'arrears' AND NOT EXISTS (
            SELECT 1 FROM arrears a
            JOIN payments p ON p.id = NEW.payment_id
            WHERE a.id = NEW.target_id AND a.contract_id = p.contract_id
        ) THEN RAISE(ABORT, 'allocation arrears target is invalid')
    END;
END;

CREATE TRIGGER validate_allocation_target_update
BEFORE UPDATE OF payment_id, target_type, target_id ON payment_allocations
BEGIN
    SELECT CASE
        WHEN NEW.target_type = 'installment' AND NOT EXISTS (
            SELECT 1 FROM installments i
            JOIN payments p ON p.id = NEW.payment_id
            WHERE i.id = NEW.target_id AND i.contract_id = p.contract_id
        ) THEN RAISE(ABORT, 'allocation installment target is invalid')
        WHEN NEW.target_type = 'deferred_debt' AND NOT EXISTS (
            SELECT 1 FROM deferred_debts d
            JOIN payments p ON p.id = NEW.payment_id
            WHERE d.id = NEW.target_id AND d.contract_id = p.contract_id
        ) THEN RAISE(ABORT, 'allocation deferred debt target is invalid')
        WHEN NEW.target_type = 'arrears' AND NOT EXISTS (
            SELECT 1 FROM arrears a
            JOIN payments p ON p.id = NEW.payment_id
            WHERE a.id = NEW.target_id AND a.contract_id = p.contract_id
        ) THEN RAISE(ABORT, 'allocation arrears target is invalid')
    END;
END;

CREATE TRIGGER validate_deferred_debt_source
BEFORE INSERT ON deferred_debts
BEGIN
    SELECT CASE WHEN NOT EXISTS (
        SELECT 1 FROM shortfall_events e
        JOIN installments i ON i.id = e.source_installment_id
        WHERE e.id = NEW.source_shortfall_event_id
          AND e.treatment = 'defer_as_debt'
          AND i.contract_id = NEW.contract_id
    ) THEN RAISE(ABORT, 'deferred debt source event is invalid') END;
END;

CREATE TRIGGER validate_arrears_source
BEFORE INSERT ON arrears
BEGIN
    SELECT CASE WHEN NOT EXISTS (
        SELECT 1 FROM shortfall_events e
        JOIN installments i ON i.id = e.source_installment_id
        WHERE e.id = NEW.source_shortfall_event_id
          AND e.treatment = 'keep_as_arrears'
          AND i.contract_id = NEW.contract_id
    ) THEN RAISE(ABORT, 'arrears source event is invalid') END;
END;

INSERT INTO app_meta(key, value) VALUES
    ('database_format_version', '1'),
    ('currency', 'DZD'),
    ('export_format_version', '1');
)SQL";

const char* kMigration2 = R"SQL(
CREATE TABLE installment_adjustments (
    id INTEGER PRIMARY KEY,
    installment_id INTEGER NOT NULL REFERENCES installments(id),
    shortfall_event_id INTEGER NOT NULL REFERENCES shortfall_events(id),
    amount_dzd INTEGER NOT NULL CHECK(amount_dzd <> 0),
    kind TEXT NOT NULL CHECK(kind IN ('shortfall_reclassification','shortfall_transfer_in')),
    status TEXT NOT NULL DEFAULT 'active' CHECK(status IN ('active','reversed')),
    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
);
CREATE INDEX idx_installment_adjustments_installment ON installment_adjustments(installment_id, status);
CREATE INDEX idx_installment_adjustments_event ON installment_adjustments(shortfall_event_id);
CREATE TRIGGER validate_installment_adjustment_insert BEFORE INSERT ON installment_adjustments BEGIN
  SELECT CASE
    WHEN NEW.kind='shortfall_reclassification' AND NOT EXISTS (SELECT 1 FROM shortfall_events e WHERE e.id=NEW.shortfall_event_id AND e.source_installment_id=NEW.installment_id AND NEW.amount_dzd=-e.shortfall_amount_dzd) THEN RAISE(ABORT, 'invalid source adjustment')
    WHEN NEW.kind='shortfall_transfer_in' AND NOT EXISTS (SELECT 1 FROM shortfall_events e WHERE e.id=NEW.shortfall_event_id AND e.treatment='transfer_to_installment' AND e.target_installment_id=NEW.installment_id AND NEW.amount_dzd=e.shortfall_amount_dzd) THEN RAISE(ABORT, 'invalid destination adjustment')
  END;
END;
)SQL";
const char* kMigration3 = R"SQL(
CREATE TABLE payment_reversals (
    id INTEGER PRIMARY KEY,
    payment_id INTEGER NOT NULL UNIQUE REFERENCES payments(id),
    reason TEXT NOT NULL CHECK(length(trim(reason)) > 0),
    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
);
CREATE INDEX idx_payment_reversals_payment ON payment_reversals(payment_id);
)SQL";

const char* kMigration4 = R"SQL(
CREATE TABLE contract_items (
    id INTEGER PRIMARY KEY,
    contract_id INTEGER NOT NULL REFERENCES contracts(id),
    line_number INTEGER NOT NULL CHECK(line_number > 0),
    description TEXT NOT NULL CHECK(length(trim(description)) > 0),
    original_price_dzd INTEGER NOT NULL CHECK(original_price_dzd >= 0),
    interest_rate_basis_points INTEGER NOT NULL CHECK(interest_rate_basis_points >= 0),
    interest_amount_dzd INTEGER NOT NULL CHECK(interest_amount_dzd >= 0),
    sale_price_dzd INTEGER NOT NULL CHECK(sale_price_dzd = original_price_dzd + interest_amount_dzd),
    is_legacy INTEGER NOT NULL DEFAULT 0 CHECK(is_legacy IN (0,1)),
    UNIQUE(contract_id, line_number)
);
INSERT INTO contract_items(contract_id,line_number,description,original_price_dzd,
    interest_rate_basis_points,interest_amount_dzd,sale_price_dzd,is_legacy)
SELECT id,1,item_description,total_price_dzd,0,0,total_price_dzd,1 FROM contracts;
CREATE INDEX idx_contract_items_contract ON contract_items(contract_id,line_number);

CREATE TABLE additional_payments (
    id INTEGER PRIMARY KEY,
    receipt_number TEXT NOT NULL UNIQUE,
    contract_id INTEGER NOT NULL REFERENCES contracts(id),
    paid_at TEXT NOT NULL,
    amount_dzd INTEGER NOT NULL CHECK(amount_dzd > 0),
    payment_method TEXT NOT NULL DEFAULT 'cash',
    notes TEXT,
    treatment TEXT NOT NULL CHECK(treatment IN ('reduce_installments','reduce_contract_balance_only')),
    status TEXT NOT NULL DEFAULT 'posted' CHECK(status IN ('posted','reversed')),
    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
);
CREATE INDEX idx_additional_payments_contract_date ON additional_payments(contract_id,paid_at);

CREATE TABLE additional_payment_allocations (
    id INTEGER PRIMARY KEY,
    additional_payment_id INTEGER NOT NULL REFERENCES additional_payments(id),
    installment_id INTEGER NOT NULL REFERENCES installments(id),
    amount_dzd INTEGER NOT NULL CHECK(amount_dzd > 0),
    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
);
CREATE INDEX idx_additional_payment_allocations_installment ON additional_payment_allocations(installment_id);
INSERT INTO settings(key,value) VALUES('default_interest_rate_basis_points','0')
    ON CONFLICT(key) DO NOTHING;
)SQL";

const char* kMigration5 = R"SQL(
CREATE TABLE independent_debts (
    id INTEGER PRIMARY KEY,
    debtor_name TEXT NOT NULL CHECK(length(trim(debtor_name)) > 0),
    description TEXT NOT NULL CHECK(length(trim(description)) > 0),
    original_amount_dzd INTEGER NOT NULL CHECK(original_amount_dzd > 0),
    created_at TEXT NOT NULL,
    notes TEXT,
    status TEXT NOT NULL DEFAULT 'open' CHECK(status IN ('open','settled','cancelled'))
);
CREATE INDEX idx_independent_debts_status ON independent_debts(status, created_at);
CREATE TABLE independent_debt_payments (
    id INTEGER PRIMARY KEY,
    debt_id INTEGER NOT NULL REFERENCES independent_debts(id),
    receipt_number TEXT NOT NULL UNIQUE,
    paid_at TEXT NOT NULL,
    amount_dzd INTEGER NOT NULL CHECK(amount_dzd > 0),
    payment_method TEXT NOT NULL DEFAULT 'cash',
    notes TEXT,
    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
);
CREATE INDEX idx_independent_debt_payments_debt_date
    ON independent_debt_payments(debt_id, paid_at, id);
)SQL";

std::string errorMessage(sqlite3* db, const std::string& prefix) {
    return prefix + ": " + (db ? sqlite3_errmsg(db) : "SQLite unavailable");
}

} // namespace

Database::Database(const std::string& path) {
    const int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
    if (sqlite3_open_v2(path.c_str(), &db_, flags, nullptr) != SQLITE_OK) {
        const auto message = errorMessage(db_, "Cannot open Taqsit database");
        if (db_) sqlite3_close(db_);
        db_ = nullptr;
        throw std::runtime_error(message);
    }
    sqlite3_busy_timeout(db_, 5000);
    execute("PRAGMA foreign_keys = ON;");
}

Database::~Database() {
    if (db_) sqlite3_close(db_);
}

void Database::execute(const std::string& sql) {
    char* error = nullptr;
    const int result = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &error);
    if (result != SQLITE_OK) {
        const std::string message = error ? error : sqlite3_errmsg(db_);
        sqlite3_free(error);
        throw std::runtime_error("SQLite execution failed: " + message);
    }
}

std::int64_t Database::scalarInt(const std::string& sql) const {
    sqlite3_stmt* statement = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &statement, nullptr) != SQLITE_OK)
        throw std::runtime_error(errorMessage(db_, "Cannot prepare scalar query"));
    const int step = sqlite3_step(statement);
    if (step != SQLITE_ROW) {
        const auto message = errorMessage(db_, "Scalar query returned no row");
        sqlite3_finalize(statement);
        throw std::runtime_error(message);
    }
    const auto value = sqlite3_column_int64(statement, 0);
    sqlite3_finalize(statement);
    return value;
}

void Database::migrate() {
    auto version = scalarInt("PRAGMA user_version;");
    if (version > 5) throw std::runtime_error("Database schema is newer than this Taqsit build");
    if (version == 0) {
        execute("BEGIN IMMEDIATE;");
        try {
            execute(kInitialSchema);
            execute("PRAGMA user_version = 1;");
            execute("COMMIT;");
            version = 1;
        } catch (...) {
            try { execute("ROLLBACK;"); } catch (...) {}
            throw;
        }
    }
    if (version < 2) {
        execute("BEGIN IMMEDIATE;");
        try {
            execute(kMigration2);
            execute("PRAGMA user_version = 2;");
            execute("COMMIT;");
        } catch (...) {
            try { execute("ROLLBACK;"); } catch (...) {}
            throw;
        }
    }
    if (version < 3) {
        execute("BEGIN IMMEDIATE;");
        try {
            execute(kMigration3);
            execute("PRAGMA user_version = 3;");
            execute("COMMIT;");
        } catch (...) {
            try { execute("ROLLBACK;"); } catch (...) {}
            throw;
        }
    }
    if (version < 4) {
        execute("BEGIN IMMEDIATE;");
        try {
            execute(kMigration4);
            execute("PRAGMA user_version = 4;");
            execute("COMMIT;");
            version = 4;
        } catch (...) {
            try { execute("ROLLBACK;"); } catch (...) {}
            throw;
        }
    }
    if (version < 5) {
        execute("BEGIN IMMEDIATE;");
        try {
            execute(kMigration5);
            execute("PRAGMA user_version = 5;");
            execute("COMMIT;");
        } catch (...) {
            try { execute("ROLLBACK;"); } catch (...) {}
            throw;
        }
    }
}


namespace {
void copyDatabase(sqlite3* destination, sqlite3* source) {
    sqlite3_backup* backup = sqlite3_backup_init(destination, "main", source, "main");
    if (!backup) throw std::runtime_error(std::string("Cannot initialize SQLite backup: ") + sqlite3_errmsg(destination));
    int rc = SQLITE_OK;
    do {
        rc = sqlite3_backup_step(backup, -1);
        if (rc == SQLITE_BUSY || rc == SQLITE_LOCKED) sqlite3_sleep(50);
    } while (rc == SQLITE_BUSY || rc == SQLITE_LOCKED);
    const int finish = sqlite3_backup_finish(backup);
    if (rc != SQLITE_DONE || finish != SQLITE_OK)
        throw std::runtime_error(std::string("SQLite backup failed: ") + sqlite3_errmsg(destination));
}

void validateOpenDatabase(sqlite3* db) {
    sqlite3_stmt* check = nullptr;
    if (sqlite3_prepare_v2(db, "PRAGMA integrity_check;", -1, &check, nullptr) != SQLITE_OK)
        throw std::runtime_error("Backup integrity check could not be prepared");
    const int step = sqlite3_step(check);
    const auto* value = step == SQLITE_ROW ? sqlite3_column_text(check, 0) : nullptr;
    const bool valid = value && std::string(reinterpret_cast<const char*>(value)) == "ok";
    sqlite3_finalize(check);
    if (!valid) throw std::runtime_error("Backup failed SQLite integrity_check");

    if (sqlite3_prepare_v2(db, "PRAGMA foreign_key_check;", -1, &check, nullptr) != SQLITE_OK)
        throw std::runtime_error("Backup foreign-key check could not be prepared");
    const int foreignKeyStep = sqlite3_step(check);
    sqlite3_finalize(check);
    if (foreignKeyStep != SQLITE_DONE)
        throw std::runtime_error("Backup contains broken foreign-key references");

    if (sqlite3_prepare_v2(db, "PRAGMA user_version;", -1, &check, nullptr) != SQLITE_OK)
        throw std::runtime_error("Backup schema version could not be read");
    const int versionStep = sqlite3_step(check);
    const auto version = versionStep == SQLITE_ROW ? sqlite3_column_int(check, 0) : -1;
    sqlite3_finalize(check);
    if (version < 1 || version > 5)
        throw std::runtime_error("Backup schema version is unsupported");

    if (sqlite3_prepare_v2(db,
        "SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name IN "
        "('app_meta','settings','beneficiaries','contracts','installments','payments',"
        "'shortfall_events','deferred_debts','arrears','payment_allocations','audit_log',"
        "'installment_adjustments','payment_reversals','contract_items','additional_payments','additional_payment_allocations',\n        'independent_debts','independent_debt_payments');",
        -1, &check, nullptr) != SQLITE_OK)
        throw std::runtime_error("Backup table validation could not be prepared");
    const int tableStep = sqlite3_step(check);
    const auto tableCount = tableStep == SQLITE_ROW ? sqlite3_column_int(check, 0) : 0;
    sqlite3_finalize(check);
    const int expectedTables = version == 1 ? 11 : (version == 2 ? 12 : (version == 3 ? 13 : (version == 4 ? 16 : 18)));
    if (tableCount != expectedTables) throw std::runtime_error("Backup does not contain the complete Taqsit schema for its version");
}
} // namespace

void Database::validateBackup(const std::string& path) {
    if (path.empty()) throw std::invalid_argument("Backup path is required");
    sqlite3* source = nullptr;
    if (sqlite3_open_v2(path.c_str(), &source, SQLITE_OPEN_READONLY | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) {
        const std::string message = source ? sqlite3_errmsg(source) : "SQLite unavailable";
        if (source) sqlite3_close(source);
        throw std::runtime_error("Cannot open backup: " + message);
    }
    try {
        validateOpenDatabase(source);
        sqlite3_close(source);
    } catch (...) {
        sqlite3_close(source);
        throw;
    }
}

void Database::backupTo(const std::string& path) const {
    if (path.empty()) throw std::invalid_argument("Backup path is required");
    sqlite3* destination = nullptr;
    if (sqlite3_open_v2(path.c_str(), &destination,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) {
        const std::string message = destination ? sqlite3_errmsg(destination) : "SQLite unavailable";
        if (destination) sqlite3_close(destination);
        throw std::runtime_error("Cannot create backup: " + message);
    }
    try {
        copyDatabase(destination, db_);
        sqlite3_close(destination);
        destination = nullptr;
        validateBackup(path);
    } catch (...) {
        if (destination) sqlite3_close(destination);
        throw;
    }
}

void Database::restoreFrom(const std::string& path) {
    validateBackup(path);
    const auto suffix = std::to_string(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
    const std::string safetyPath = path + ".taqsit-restore-safety-" + suffix;
    backupTo(safetyPath);

    sqlite3* source = nullptr;
    if (sqlite3_open_v2(path.c_str(), &source, SQLITE_OPEN_READONLY | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) {
        const std::string message = source ? sqlite3_errmsg(source) : "SQLite unavailable";
        if (source) sqlite3_close(source);
        std::remove(safetyPath.c_str());
        throw std::runtime_error("Cannot open restore source: " + message);
    }

    try {
        copyDatabase(db_, source);
        sqlite3_close(source);
        source = nullptr;
        validateOpenDatabase(db_);
        migrate();
        std::remove(safetyPath.c_str());
    } catch (...) {
        if (source) sqlite3_close(source);
        try {
            sqlite3* safety = nullptr;
            if (sqlite3_open_v2(safetyPath.c_str(), &safety, SQLITE_OPEN_READONLY | SQLITE_OPEN_FULLMUTEX, nullptr) == SQLITE_OK) {
                copyDatabase(db_, safety);
                sqlite3_close(safety);
            } else if (safety) sqlite3_close(safety);
        } catch (...) {}
        std::remove(safetyPath.c_str());
        throw;
    }
}

} // namespace taqsit
