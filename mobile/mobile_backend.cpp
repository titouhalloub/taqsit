#include "mobile_backend.h"

#include "application/master_data_service.h"

#include <QDate>
#include <QStandardPaths>
#include <QDir>
#include <QFileInfo>
#include <stdexcept>

namespace taqsit {

MobileBackend::MobileBackend(QObject* parent) : QObject(parent) {
    const QString dataDirectory = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dataDirectory.isEmpty() || !QDir().mkpath(dataDirectory))
        throw std::runtime_error("تعذر إنشاء مجلد بيانات التطبيق");
    const QString databasePath = QDir(dataDirectory).filePath("taqsit.sqlite");
    database_ = std::make_unique<Database>(databasePath.toStdString());
    // The desktop entry point runs migrations before any query. Android must do
    // the same or the first dashboard query will hit a database with no tables.
    database_->migrate();
}

int MobileBackend::activeBeneficiaryCount() const {
    return static_cast<int>(database_->scalarInt(
        "SELECT COUNT(*) FROM beneficiaries WHERE status='active'"));
}

QVariantList MobileBackend::beneficiaries() const {
    BeneficiaryService service(*database_);
    QVariantList rows;
    for (const auto& item : service.list()) {
        QVariantMap row;
        row.insert("id", QVariant::fromValue<qlonglong>(item.id));
        row.insert("number", QString::fromStdString(item.beneficiaryNumber));
        row.insert("name", QString::fromStdString(item.fullName));
        row.insert("phone", QString::fromStdString(item.phone));
        row.insert("address", QString::fromStdString(item.address));
        row.insert("status", QString::fromStdString(item.status));
        rows.push_back(row);
    }
    return rows;
}

QVariantMap MobileBackend::createBeneficiary(const QString& name,
                                              const QString& phone,
                                              const QString& address) {
    try {
        BeneficiaryService service(*database_);
        NewBeneficiary request;
        request.fullName = name.trimmed().toStdString();
        request.phone = phone.trimmed().toStdString();
        request.address = address.trimmed().toStdString();
        request.registeredAt = QDate::currentDate().toString(Qt::ISODate).toStdString();
        const auto created = service.create(request);
        emit dataChanged();
        return {{"ok", true}, {"id", QVariant::fromValue<qlonglong>(created.id)}};
    } catch (const std::exception& error) {
        return {{"ok", false}, {"error", QString::fromUtf8(error.what())}};
    }
}

}
