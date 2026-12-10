#include "application/master_data_service.h"
#include "storage/database.h"

#include <QApplication>
#include <QAbstractItemView>
#include <QDate>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>
#include <QWidget>

#include <memory>
#include <stdexcept>

namespace {

class MainWindow final : public QWidget {
public:
    explicit MainWindow(taqsit::Database& database)
        : database_(database), beneficiaries_(database) {
        setWindowTitle(QStringLiteral("تقسيط — إدارة المستفيدين"));
        resize(920, 620);
        setLayoutDirection(Qt::RightToLeft);

        auto* root = new QVBoxLayout(this);
        auto* actions = new QHBoxLayout;
        auto* addButton = new QPushButton(QStringLiteral("إضافة مستفيد"));
        actions->addStretch();
        actions->addWidget(addButton);
        root->addLayout(actions);

        table_ = new QTableWidget(this);
        table_->setColumnCount(5);
        table_->setHorizontalHeaderLabels({
            QStringLiteral("الرقم"), QStringLiteral("الاسم"),
            QStringLiteral("الهاتف"), QStringLiteral("العنوان"),
            QStringLiteral("الحالة")
        });
        table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table_->setSelectionBehavior(QAbstractItemView::SelectRows);
        table_->setSelectionMode(QAbstractItemView::SingleSelection);
        table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table_->verticalHeader()->setVisible(false);
        root->addWidget(table_);

        connect(addButton, &QPushButton::clicked, this, [this] { addBeneficiary(); });
        refresh();
    }

private:
    void refresh() {
        try {
            const auto rows = beneficiaries_.list();
            table_->setRowCount(static_cast<int>(rows.size()));
            for (int row = 0; row < static_cast<int>(rows.size()); ++row) {
                const auto& item = rows[static_cast<std::size_t>(row)];
                table_->setItem(row, 0, new QTableWidgetItem(QString::fromStdString(item.beneficiaryNumber)));
                table_->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(item.fullName)));
                table_->setItem(row, 2, new QTableWidgetItem(QString::fromStdString(item.phone)));
                table_->setItem(row, 3, new QTableWidgetItem(QString::fromStdString(item.address)));
                table_->setItem(row, 4, new QTableWidgetItem(
                    item.status == "active" ? QStringLiteral("نشط") : QStringLiteral("مؤرشف")));
            }
        } catch (const std::exception& error) {
            QMessageBox::critical(this, QStringLiteral("خطأ"), QString::fromUtf8(error.what()));
        }
    }

    void addBeneficiary() {
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("إضافة مستفيد جديد"));
        dialog.setLayoutDirection(Qt::RightToLeft);
        auto* form = new QFormLayout(&dialog);
        auto* name = new QLineEdit(&dialog);
        auto* phone = new QLineEdit(&dialog);
        auto* address = new QLineEdit(&dialog);
        form->addRow(QStringLiteral("الاسم الكامل *"), name);
        form->addRow(QStringLiteral("رقم الهاتف"), phone);
        form->addRow(QStringLiteral("العنوان"), address);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
        form->addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

        if (dialog.exec() != QDialog::Accepted) return;
        if (name->text().trimmed().isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("بيانات ناقصة"), QStringLiteral("يرجى إدخال اسم المستفيد."));
            return;
        }

        try {
            beneficiaries_.create({
                name->text().trimmed().toStdString(),
                phone->text().trimmed().toStdString(),
                address->text().trimmed().toStdString(),
                QDate::currentDate().toString(Qt::ISODate).toStdString()
            });
            refresh();
        } catch (const std::exception& error) {
            QMessageBox::critical(this, QStringLiteral("تعذر الحفظ"), QString::fromUtf8(error.what()));
        }
    }

    taqsit::Database& database_;
    taqsit::BeneficiaryService beneficiaries_;
    QTableWidget* table_ = nullptr;
};

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Taqsit"));
    QApplication::setOrganizationName(QStringLiteral("Taqsit"));

    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (!QDir().mkpath(dataDir)) {
        QMessageBox::critical(nullptr, QStringLiteral("خطأ"), QStringLiteral("تعذر إنشاء مجلد بيانات التطبيق."));
        return 1;
    }

    try {
        const QString dbPath = QDir(dataDir).filePath(QStringLiteral("taqsit.sqlite"));
        taqsit::Database database(dbPath.toStdString());
        database.migrate();
        MainWindow window(database);
        window.show();
        return app.exec();
    } catch (const std::exception& error) {
        QMessageBox::critical(nullptr, QStringLiteral("خطأ في تشغيل تقسيط"), QString::fromUtf8(error.what()));
        return 1;
    }
}
