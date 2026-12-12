#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <memory>

#include "storage/database.h"

namespace taqsit {
class MobileBackend final : public QObject {
    Q_OBJECT
    Q_PROPERTY(int activeBeneficiaryCount READ activeBeneficiaryCount NOTIFY dataChanged)

public:
    explicit MobileBackend(QObject* parent = nullptr);
    int activeBeneficiaryCount() const;

    Q_INVOKABLE QVariantList beneficiaries() const;
    Q_INVOKABLE QVariantMap createBeneficiary(const QString& name,
                                               const QString& phone,
                                               const QString& address);

signals:
    void dataChanged();

private:
    std::unique_ptr<Database> database_;
};
}
