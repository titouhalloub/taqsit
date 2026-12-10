#include "application/master_data_service.h"
#include "application/payment_service.h"
#include "domain/shortfall_treatment.h"
#include "storage/database.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QDate>
#include <QDateEdit>
#include <QComboBox>
#include <QRadioButton>
#include <QGroupBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QInputDialog>
#include <QStringList>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>
#include <QWidget>

#include <cstdint>
#include <algorithm>
#include <optional>
#include <string>
#include <stdexcept>

namespace {

QString statusText(const std::string& value) {
    if (value == "active") return QStringLiteral("نشط");
    if (value == "completed") return QStringLiteral("مكتمل");
    if (value == "cancelled") return QStringLiteral("ملغى");
    if (value == "unpaid") return QStringLiteral("غير مدفوع");
    if (value == "partial") return QStringLiteral("مدفوع جزئياً");
    if (value == "paid") return QStringLiteral("مدفوع");
    if (value == "settled") return QStringLiteral("مسدد بالكامل");
    if (value == "closed") return QStringLiteral("مؤرشف");
    if (value == "reversed") return QStringLiteral("معكوس");
    return QString::fromStdString(value);
}

QString moneyText(taqsit::Money value) {
    return QString::number(static_cast<qlonglong>(value.dinars())) + QStringLiteral(" دج");
}

std::int64_t readAmount(const QLineEdit* field, const QString& label) {
    bool ok = false;
    const auto value = field->text().trimmed().toLongLong(&ok);
    if (!ok || value < 0) throw std::invalid_argument((label + QStringLiteral(": أدخل مبلغاً صحيحاً غير سالب.")).toStdString());
    return static_cast<std::int64_t>(value);
}

class MainWindow final : public QWidget {
public:
    explicit MainWindow(taqsit::Database& database)
        : database_(database), beneficiaries_(database), contracts_(database) {
        setWindowTitle(QStringLiteral("تقسيط — إدارة المستفيدين والعقود"));
        resize(1180, 760);
        setLayoutDirection(Qt::RightToLeft);

        auto* root = new QVBoxLayout(this);
        auto* beneficiaryActions = new QHBoxLayout;
        auto* addBeneficiaryButton = new QPushButton(QStringLiteral("إضافة مستفيد"));
        archiveButton_ = new QPushButton(QStringLiteral("أرشفة المستفيد"));
        auto* addContractButton = new QPushButton(QStringLiteral("إنشاء عقد"));
        auto* postPaymentButton = new QPushButton(QStringLiteral("تسجيل دفعة للقسط المحدد"));
        auto* paymentHistoryButton = new QPushButton(QStringLiteral("سجل الدفعات وتصحيحها"));
        beneficiaryActions->addWidget(addBeneficiaryButton);
        beneficiaryActions->addWidget(archiveButton_);
        beneficiaryActions->addStretch();
        beneficiaryActions->addWidget(addContractButton);
        beneficiaryActions->addWidget(postPaymentButton);
        beneficiaryActions->addWidget(paymentHistoryButton);
        root->addLayout(beneficiaryActions);

        auto* beneficiaryTitle = new QLabel(QStringLiteral("المستفيدون"));
        root->addWidget(beneficiaryTitle);
        beneficiariesTable_ = makeTable(
            {QStringLiteral("الرقم"), QStringLiteral("الاسم"), QStringLiteral("الهاتف"),
             QStringLiteral("العنوان"), QStringLiteral("الحالة")});
        beneficiariesTable_->setMaximumHeight(245);
        root->addWidget(beneficiariesTable_);

        auto* contractTitle = new QLabel(QStringLiteral("عقود المستفيد المحدد"));
        root->addWidget(contractTitle);
        contractsTable_ = makeTable(
            {QStringLiteral("رقم العقد"), QStringLiteral("السلعة / الخدمة"),
             QStringLiteral("السعر"), QStringLiteral("التسبيق"),
             QStringLiteral("الممول"), QStringLiteral("عدد الأقساط"), QStringLiteral("الحالة")});
        contractsTable_->setMaximumHeight(210);
        root->addWidget(contractsTable_);

        root->addWidget(new QLabel(QStringLiteral("جدول أقساط العقد المحدد")));
        installmentsTable_ = makeTable(
            {QStringLiteral("القسط"), QStringLiteral("تاريخ الاستحقاق"),
             QStringLiteral("المبلغ"), QStringLiteral("المدفوع"), QStringLiteral("الحالة")});
        root->addWidget(installmentsTable_);

        auto* obligationActions = new QHBoxLayout;
        auto* obligationKind = new QComboBox(this);
        obligationKind->addItem(QStringLiteral("الديون المستقلة"), static_cast<int>(taqsit::ObligationKind::DeferredDebt));
        obligationKind->addItem(QStringLiteral("المتأخرات"), static_cast<int>(taqsit::ObligationKind::Arrears));
        auto* settleButton = new QPushButton(QStringLiteral("تسديد الالتزام المحدد"));
        obligationActions->addWidget(new QLabel(QStringLiteral("عرض الالتزامات:")));
        obligationActions->addWidget(obligationKind);
        obligationActions->addWidget(settleButton);
        obligationActions->addStretch();
        root->addLayout(obligationActions);
        obligationsTable_ = makeTable({QStringLiteral("المستفيد"), QStringLiteral("رقم العقد"),
            QStringLiteral("الأصل"), QStringLiteral("المسدد"), QStringLiteral("المتبقي"), QStringLiteral("الحالة")});
        root->addWidget(obligationsTable_);

        connect(obligationKind, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this, obligationKind] { refreshObligations(static_cast<taqsit::ObligationKind>(obligationKind->currentData().toInt())); });
        connect(settleButton, &QPushButton::clicked, this,
            [this, obligationKind] { settleObligation(static_cast<taqsit::ObligationKind>(obligationKind->currentData().toInt())); });

        connect(addBeneficiaryButton, &QPushButton::clicked, this, [this] { addBeneficiary(); });
        connect(archiveButton_, &QPushButton::clicked, this, [this] { archiveBeneficiary(); });
        connect(addContractButton, &QPushButton::clicked, this, [this] { addContract(); });
        connect(postPaymentButton, &QPushButton::clicked, this, [this] { postInstallmentPayment(); });
        connect(paymentHistoryButton, &QPushButton::clicked, this, [this] { openPaymentHistory(); });
        connect(beneficiariesTable_, &QTableWidget::itemSelectionChanged, this, [this] { refreshContracts(); });
        connect(contractsTable_, &QTableWidget::itemSelectionChanged, this, [this] { refreshInstallments(); });
        refreshBeneficiaries();
        refreshObligations(taqsit::ObligationKind::DeferredDebt);
    }

private:
    QTableWidget* makeTable(const QStringList& headers) {
        auto* table = new QTableWidget(this);
        table->setColumnCount(headers.size());
        table->setHorizontalHeaderLabels(headers);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table->verticalHeader()->setVisible(false);
        return table;
    }

    std::int64_t selectedId(QTableWidget* table) const {
        const int row = table->currentRow();
        if (row < 0) return 0;
        const auto* item = table->item(row, 0);
        return item ? item->data(Qt::UserRole).toLongLong() : 0;
    }

    void refreshBeneficiaries() {
        try {
            const auto rows = beneficiaries_.list();
            beneficiariesTable_->setRowCount(static_cast<int>(rows.size()));
            for (int row = 0; row < static_cast<int>(rows.size()); ++row) {
                const auto& item = rows[static_cast<std::size_t>(row)];
                auto* number = new QTableWidgetItem(QString::fromStdString(item.beneficiaryNumber));
                number->setData(Qt::UserRole, static_cast<qlonglong>(item.id));
                beneficiariesTable_->setItem(row, 0, number);
                beneficiariesTable_->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(item.fullName)));
                beneficiariesTable_->setItem(row, 2, new QTableWidgetItem(QString::fromStdString(item.phone)));
                beneficiariesTable_->setItem(row, 3, new QTableWidgetItem(QString::fromStdString(item.address)));
                beneficiariesTable_->setItem(row, 4, new QTableWidgetItem(
                    statusText(item.status)));
            }
            archiveButton_->setEnabled(false);
            contractsTable_->setRowCount(0);
            installmentsTable_->setRowCount(0);
        } catch (const std::exception& error) {
            showError(QStringLiteral("تعذر تحميل المستفيدين"), error);
        }
    }

    void refreshContracts() {
        const auto beneficiaryId = selectedId(beneficiariesTable_);
        archiveButton_->setEnabled(beneficiaryId > 0 &&
            beneficiariesTable_->item(beneficiariesTable_->currentRow(), 4)->text() == QStringLiteral("نشط"));
        contractsTable_->setRowCount(0);
        installmentsTable_->setRowCount(0);
        if (beneficiaryId <= 0) return;
        try {
            const auto rows = contracts_.listForBeneficiary(beneficiaryId);
            contractsTable_->setRowCount(static_cast<int>(rows.size()));
            for (int row = 0; row < static_cast<int>(rows.size()); ++row) {
                const auto& item = rows[static_cast<std::size_t>(row)];
                auto* number = new QTableWidgetItem(QString::fromStdString(item.contractNumber));
                number->setData(Qt::UserRole, static_cast<qlonglong>(item.id));
                contractsTable_->setItem(row, 0, number);
                contractsTable_->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(item.itemDescription)));
                contractsTable_->setItem(row, 2, new QTableWidgetItem(moneyText(item.totalPrice)));
                contractsTable_->setItem(row, 3, new QTableWidgetItem(moneyText(item.downPayment)));
                contractsTable_->setItem(row, 4, new QTableWidgetItem(moneyText(item.financedBalance)));
                contractsTable_->setItem(row, 5, new QTableWidgetItem(QString::number(item.installmentCount)));
                contractsTable_->setItem(row, 6, new QTableWidgetItem(statusText(item.status)));
            }
        } catch (const std::exception& error) {
            showError(QStringLiteral("تعذر تحميل العقود"), error);
        }
    }

    void refreshInstallments() {
        const auto contractId = selectedId(contractsTable_);
        installmentsTable_->setRowCount(0);
        if (contractId <= 0) return;
        try {
            const auto rows = contracts_.listInstallments(contractId);
            installmentsTable_->setRowCount(static_cast<int>(rows.size()));
            for (int row = 0; row < static_cast<int>(rows.size()); ++row) {
                const auto& item = rows[static_cast<std::size_t>(row)];
                auto* sequence = new QTableWidgetItem(QString::number(item.sequenceNumber));
                sequence->setData(Qt::UserRole, static_cast<qlonglong>(item.id));
                installmentsTable_->setItem(row, 0, sequence);
                installmentsTable_->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(item.dueDate)));
                installmentsTable_->setItem(row, 2, new QTableWidgetItem(moneyText(item.scheduledAmount)));
                installmentsTable_->setItem(row, 3, new QTableWidgetItem(moneyText(item.paidAmount)));
                installmentsTable_->setItem(row, 4, new QTableWidgetItem(QString::fromStdString(item.status)));
            }
            if (!rows.empty()) installmentsTable_->setCurrentCell(0, 0);
        } catch (const std::exception& error) {
            showError(QStringLiteral("تعذر تحميل الأقساط"), error);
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
            beneficiaries_.create({name->text().trimmed().toStdString(),
                phone->text().trimmed().toStdString(), address->text().trimmed().toStdString(),
                QDate::currentDate().toString(Qt::ISODate).toStdString()});
            refreshBeneficiaries();
        } catch (const std::exception& error) { showError(QStringLiteral("تعذر الحفظ"), error); }
    }

    void archiveBeneficiary() {
        const auto id = selectedId(beneficiariesTable_);
        if (id <= 0) return;
        bool accepted = false;
        const auto reason = QInputDialog::getText(this, QStringLiteral("أرشفة المستفيد"),
            QStringLiteral("سبب الأرشفة (إلزامي):"), QLineEdit::Normal, QString(), &accepted).trimmed();
        if (!accepted) return;
        if (reason.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("سبب مطلوب"), QStringLiteral("لا يمكن الأرشفة دون تسجيل السبب."));
            return;
        }
        try { beneficiaries_.close(id, reason.toStdString()); refreshBeneficiaries(); }
        catch (const std::exception& error) { showError(QStringLiteral("تعذرت الأرشفة"), error); }
    }

    void addContract() {
        const auto beneficiaryId = selectedId(beneficiariesTable_);
        if (beneficiaryId <= 0) {
            QMessageBox::information(this, QStringLiteral("اختر مستفيداً"), QStringLiteral("حدد مستفيداً نشطاً أولاً."));
            return;
        }
        const int selectedRow = beneficiariesTable_->currentRow();
        if (beneficiariesTable_->item(selectedRow, 4)->text() != QStringLiteral("نشط")) {
            QMessageBox::warning(this, QStringLiteral("مستفيد مؤرشف"), QStringLiteral("لا يمكن إنشاء عقد لمستفيد مؤرشف."));
            return;
        }
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("إنشاء عقد تقسيط"));
        dialog.setLayoutDirection(Qt::RightToLeft);
        auto* form = new QFormLayout(&dialog);
        auto* description = new QLineEdit(&dialog);
        auto* total = new QLineEdit(&dialog);
        auto* down = new QLineEdit(QStringLiteral("0"), &dialog);
        auto* count = new QSpinBox(&dialog);
        count->setRange(1, 600);
        count->setValue(12);
        auto* firstDue = new QDateEdit(QDate::currentDate().addMonths(1), &dialog);
        firstDue->setCalendarPopup(true);
        firstDue->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
        form->addRow(QStringLiteral("السلعة / الخدمة *"), description);
        form->addRow(QStringLiteral("السعر الإجمالي (دج) *"), total);
        form->addRow(QStringLiteral("التسبيق (دج)"), down);
        form->addRow(QStringLiteral("عدد الأقساط الشهرية"), count);
        form->addRow(QStringLiteral("تاريخ أول استحقاق"), firstDue);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
        form->addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        try {
            if (description->text().trimmed().isEmpty())
                throw std::invalid_argument("Item description is required");
            const auto totalAmount = readAmount(total, QStringLiteral("السعر الإجمالي"));
            const auto downAmount = readAmount(down, QStringLiteral("التسبيق"));
            const auto date = firstDue->date();
            const auto record = contracts_.create({beneficiaryId, description->text().trimmed().toStdString(),
                taqsit::Money(totalAmount), taqsit::Money(downAmount), count->value(),
                taqsit::Date{date.year(), date.month(), date.day()}});
            refreshContracts();
            QMessageBox::information(this, QStringLiteral("تم إنشاء العقد"),
                QStringLiteral("رقم العقد: ") + QString::fromStdString(record.contractNumber));
        } catch (const std::exception& error) { showError(QStringLiteral("تعذر إنشاء العقد"), error); }
    }


    void refreshObligations(taqsit::ObligationKind kind) {
        try {
            taqsit::PaymentService payments(database_);
            const auto rows = payments.listObligations(kind);
            obligationsTable_->setRowCount(static_cast<int>(rows.size()));
            for (int row = 0; row < static_cast<int>(rows.size()); ++row) {
                const auto& item = rows[static_cast<std::size_t>(row)];
                auto* identity = new QTableWidgetItem(QString::fromStdString(item.beneficiaryName));
                identity->setData(Qt::UserRole, static_cast<qlonglong>(item.id));
                identity->setData(Qt::UserRole + 1, static_cast<int>(kind));
                obligationsTable_->setItem(row, 0, identity);
                obligationsTable_->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(item.contractNumber)));
                obligationsTable_->setItem(row, 2, new QTableWidgetItem(moneyText(item.originalAmount)));
                obligationsTable_->setItem(row, 3, new QTableWidgetItem(moneyText(item.settledAmount)));
                auto* outstanding = new QTableWidgetItem(moneyText(item.outstandingAmount));
                outstanding->setData(Qt::UserRole, static_cast<qlonglong>(item.outstandingAmount.dinars()));
                obligationsTable_->setItem(row, 4, outstanding);
                obligationsTable_->setItem(row, 5, new QTableWidgetItem(statusText(item.status)));
            }
        } catch (const std::exception& error) {
            showError(QStringLiteral("تعذر تحميل الالتزامات"), error);
        }
    }

    void settleObligation(taqsit::ObligationKind kind) {
        const int row = obligationsTable_->currentRow();
        if (row < 0 || !obligationsTable_->item(row, 0)) {
            QMessageBox::information(this, QStringLiteral("اختر التزاماً"), QStringLiteral("حدد ديناً أو متأخرات أولاً."));
            return;
        }
        const auto* identity = obligationsTable_->item(row, 0);
        if (identity->data(Qt::UserRole + 1).toInt() != static_cast<int>(kind)) {
            QMessageBox::warning(this, QStringLiteral("تغير نوع القائمة"), QStringLiteral("أعد تحديد الالتزام من القائمة الحالية."));
            return;
        }
        const auto id = identity->data(Qt::UserRole).toLongLong();
        const auto maxOutstanding = obligationsTable_->item(row, 4)->data(Qt::UserRole).toLongLong();
        if (maxOutstanding <= 0) {
            QMessageBox::information(this, QStringLiteral("لا يوجد رصيد"), QStringLiteral("هذا الالتزام مسدد بالكامل."));
            return;
        }
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("تسديد التزام"));
        dialog.setLayoutDirection(Qt::RightToLeft);
        auto* form = new QFormLayout(&dialog);
        auto* amount = new QLineEdit(QString::number(maxOutstanding), &dialog);
        auto* receipt = new QLineEdit(QStringLiteral("RC-%1").arg(QDateTime::currentDateTime().toString("yyyyMMddHHmmss")), &dialog);
        auto* paidAt = new QDateEdit(QDate::currentDate(), &dialog);
        paidAt->setCalendarPopup(true);
        paidAt->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
        auto* method = new QComboBox(&dialog);
        method->addItem(QStringLiteral("نقداً"), QStringLiteral("cash"));
        method->addItem(QStringLiteral("تحويل"), QStringLiteral("transfer"));
        method->addItem(QStringLiteral("شيك"), QStringLiteral("cheque"));
        form->addRow(QStringLiteral("المبلغ (دج)"), amount);
        form->addRow(QStringLiteral("رقم الوصل"), receipt);
        form->addRow(QStringLiteral("تاريخ الدفع"), paidAt);
        form->addRow(QStringLiteral("طريقة الدفع"), method);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
        form->addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        try {
            const auto paid = readAmount(amount, QStringLiteral("المبلغ"));
            if (paid <= 0 || paid > maxOutstanding) throw std::invalid_argument("المبلغ يجب أن يكون أكبر من صفر ولا يتجاوز الرصيد المتبقي.");
            if (receipt->text().trimmed().isEmpty()) throw std::invalid_argument("رقم الوصل مطلوب.");
            taqsit::PaymentService payments(database_);
            const auto result = payments.postObligationSettlement(kind, {
                id, receipt->text().trimmed().toStdString(),
                paidAt->date().toString(Qt::ISODate).toStdString(), taqsit::Money(paid),
                method->currentData().toString().toStdString(), std::string()
            });
            refreshObligations(kind);
            QMessageBox::information(this, QStringLiteral("تم التسديد"),
                QStringLiteral("تم تسجيل التسديد. رقم العملية: %1\\nالرصيد المتبقي: %2")
                    .arg(static_cast<qlonglong>(result.paymentId)).arg(moneyText(result.outstandingAfter)));
        } catch (const std::exception& error) {
            showError(QStringLiteral("تعذر تسجيل التسديد"), error);
        }
    }


    void openPaymentHistory() {
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("سجل الدفعات وتصحيحها"));
        dialog.setLayoutDirection(Qt::RightToLeft);
        dialog.resize(900, 520);
        auto* layout = new QVBoxLayout(&dialog);
        auto* table = makeTable({QStringLiteral("رقم العملية"), QStringLiteral("رقم الوصل"),
            QStringLiteral("التاريخ"), QStringLiteral("المستفيد"), QStringLiteral("العقد"),
            QStringLiteral("المبلغ"), QStringLiteral("الحالة")});
        layout->addWidget(table);
        auto* actions = new QHBoxLayout;
        auto* reverseButton = new QPushButton(QStringLiteral("عكس الدفعة المحددة"));
        auto* closeButton = new QPushButton(QStringLiteral("إغلاق"));
        reverseButton->setEnabled(false);
        actions->addWidget(reverseButton);
        actions->addStretch();
        actions->addWidget(closeButton);
        layout->addLayout(actions);

        taqsit::PaymentService payments(database_);
        const auto refresh = [&] {
            const auto rows = payments.listPayments();
            table->setRowCount(static_cast<int>(rows.size()));
            for (int row = 0; row < static_cast<int>(rows.size()); ++row) {
                const auto& item = rows[static_cast<std::size_t>(row)];
                auto* id = new QTableWidgetItem(QString::number(static_cast<qlonglong>(item.id)));
                id->setData(Qt::UserRole, static_cast<qlonglong>(item.id));
                table->setItem(row, 0, id);
                table->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(item.receiptNumber)));
                table->setItem(row, 2, new QTableWidgetItem(QString::fromStdString(item.paidAt)));
                table->setItem(row, 3, new QTableWidgetItem(QString::fromStdString(item.beneficiaryName)));
                table->setItem(row, 4, new QTableWidgetItem(QString::fromStdString(item.contractNumber)));
                table->setItem(row, 5, new QTableWidgetItem(moneyText(item.amount)));
                auto* status = new QTableWidgetItem(statusText(item.status));
                status->setData(Qt::UserRole, QString::fromStdString(item.status));
                table->setItem(row, 6, status);
            }
            reverseButton->setEnabled(false);
        };
        refresh();
        connect(table, &QTableWidget::itemSelectionChanged, &dialog, [table, reverseButton] {
            const int row = table->currentRow();
            reverseButton->setEnabled(row >= 0 && table->item(row, 6) &&
                table->item(row, 6)->data(Qt::UserRole).toString() == QStringLiteral("posted"));
        });
        connect(reverseButton, &QPushButton::clicked, &dialog, [&] {
            const int row = table->currentRow();
            if (row < 0 || !table->item(row, 0)) return;
            const auto paymentId = table->item(row, 0)->data(Qt::UserRole).toLongLong();
            bool accepted = false;
            const auto reason = QInputDialog::getText(&dialog, QStringLiteral("عكس دفعة"),
                QStringLiteral("سبب العكس (إلزامي):"), QLineEdit::Normal, QString(), &accepted).trimmed();
            if (!accepted) return;
            if (reason.isEmpty()) {
                QMessageBox::warning(&dialog, QStringLiteral("سبب مطلوب"),
                    QStringLiteral("لا يمكن عكس الدفعة دون تسجيل سبب واضح."));
                return;
            }
            if (QMessageBox::question(&dialog, QStringLiteral("تأكيد العكس"),
                QStringLiteral("سيتم تسجيل حركة عكس محاسبية مع الاحتفاظ بالدفعة الأصلية. هل تريد المتابعة؟"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
            try {
                payments.reversePayment(paymentId, reason.toStdString());
                refresh();
                QMessageBox::information(&dialog, QStringLiteral("تم العكس"),
                    QStringLiteral("تم تسجيل العكس وتحديث الأرصدة. بقيت الدفعة الأصلية محفوظة في السجل."));
            } catch (const std::exception& error) {
                QMessageBox::warning(&dialog, QStringLiteral("تعذر عكس الدفعة"), QString::fromUtf8(error.what()));
            }
        });
        connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
        dialog.exec();
        refreshInstallments();
        refreshObligations(taqsit::ObligationKind::DeferredDebt);
    }

    void postInstallmentPayment() {
        const auto installmentId = selectedId(installmentsTable_);
        const auto contractId = selectedId(contractsTable_);
        if (installmentId <= 0 || contractId <= 0) {
            QMessageBox::information(this, QStringLiteral("اختر قسطاً"), QStringLiteral("حدد عقداً ثم اختر القسط المراد تحصيله."));
            return;
        }
        try {
            const auto installments = contracts_.listInstallments(contractId);
            const auto selected = std::find_if(installments.begin(), installments.end(),
                [installmentId](const taqsit::InstallmentListItem& item) { return item.id == installmentId; });
            if (selected == installments.end()) throw std::runtime_error("Selected installment was not found");
            const auto outstanding = selected->scheduledAmount.dinars() - selected->paidAmount.dinars();
            if (outstanding <= 0) throw std::invalid_argument("لا يوجد رصيد مستحق على هذا القسط.");

            QDialog dialog(this);
            dialog.setWindowTitle(QStringLiteral("تسجيل دفعة"));
            dialog.setLayoutDirection(Qt::RightToLeft);
            auto* form = new QFormLayout(&dialog);
            auto* amount = new QLineEdit(QString::number(static_cast<qlonglong>(outstanding)), &dialog);
            auto* receipt = new QLineEdit(QStringLiteral("RC-%1").arg(QDateTime::currentDateTime().toString("yyyyMMddHHmmss")), &dialog);
            auto* paidAt = new QDateEdit(QDate::currentDate(), &dialog);
            paidAt->setCalendarPopup(true);
            paidAt->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
            auto* method = new QComboBox(&dialog);
            method->addItem(QStringLiteral("نقداً"), QStringLiteral("cash"));
            method->addItem(QStringLiteral("تحويل"), QStringLiteral("transfer"));
            method->addItem(QStringLiteral("شيك"), QStringLiteral("cheque"));
            form->addRow(QStringLiteral("المبلغ المدفوع (دج)"), amount);
            form->addRow(QStringLiteral("رقم الوصل"), receipt);
            form->addRow(QStringLiteral("تاريخ الدفع"), paidAt);
            form->addRow(QStringLiteral("طريقة الدفع"), method);

            auto* group = new QGroupBox(QStringLiteral("معالجة النقص في القسط"), &dialog);
            auto* choices = new QVBoxLayout(group);
            auto* transfer = new QRadioButton(QStringLiteral("إضافة النقص إلى قسط آخر أختاره"), group);
            auto* defer = new QRadioButton(QStringLiteral("تأجيل النقص كدين مستقل قابل للتسديد لاحقاً"), group);
            auto* arrears = new QRadioButton(QStringLiteral("إبقاء النقص كمتأخرات دون ربطه بقسط آخر"), group);
            auto* target = new QComboBox(group);
            target->addItem(QStringLiteral("اختر القسط المستهدف..."), QVariant());
            for (const auto& item : installments) {
                if (item.id == installmentId) continue;
                target->addItem(QStringLiteral("القسط %1 — %2 — %3").arg(item.sequenceNumber)
                    .arg(QString::fromStdString(item.dueDate)).arg(moneyText(item.scheduledAmount)),
                    QVariant::fromValue<qlonglong>(item.id));
            }
            choices->addWidget(transfer);
            choices->addWidget(target);
            choices->addWidget(defer);
            choices->addWidget(arrears);
            form->addRow(group);
            group->hide();
            target->setEnabled(false);
            const auto updateGroup = [amount, group, target, transfer, outstanding] {
                bool ok = false;
                const auto paid = amount->text().trimmed().toLongLong(&ok);
                const bool partial = ok && paid > 0 && paid < outstanding;
                group->setVisible(partial);
                target->setEnabled(partial && transfer->isChecked());
            };
            connect(amount, &QLineEdit::textChanged, &dialog, updateGroup);
            connect(transfer, &QRadioButton::toggled, &dialog, [target](bool checked) { target->setEnabled(checked); });
            connect(defer, &QRadioButton::toggled, &dialog, [target](bool checked) { if (checked) target->setEnabled(false); });
            connect(arrears, &QRadioButton::toggled, &dialog, [target](bool checked) { if (checked) target->setEnabled(false); });

            auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
            form->addRow(buttons);
            connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
            connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
            if (dialog.exec() != QDialog::Accepted) return;

            const auto paid = readAmount(amount, QStringLiteral("المبلغ المدفوع"));
            if (paid <= 0 || receipt->text().trimmed().isEmpty()) throw std::invalid_argument("المبلغ ورقم الوصل مطلوبان.");
            std::optional<taqsit::ShortfallTreatment> treatment;
            std::optional<std::int64_t> targetId;
            if (paid < outstanding) {
                if (transfer->isChecked()) {
                    if (!target->currentData().isValid()) throw std::invalid_argument("اختر القسط الذي سيضاف إليه النقص.");
                    treatment = taqsit::ShortfallTreatment::TransferToInstallment;
                    targetId = target->currentData().toLongLong();
                } else if (defer->isChecked()) {
                    treatment = taqsit::ShortfallTreatment::DeferAsSeparateDebt;
                } else if (arrears->isChecked()) {
                    treatment = taqsit::ShortfallTreatment::KeepAsArrears;
                } else {
                    throw std::invalid_argument("اختر إحدى طرق معالجة النقص الثلاث.");
                }
            }
            taqsit::PaymentService payments(database_);
            const auto result = payments.postInstallmentPayment({
                installmentId, receipt->text().trimmed().toStdString(),
                paidAt->date().toString(Qt::ISODate).toStdString(), taqsit::Money(paid),
                method->currentData().toString().toStdString(), std::string(), treatment, targetId
            });
            refreshInstallments();
            QMessageBox::information(this, QStringLiteral("تم التحصيل"),
                QStringLiteral("تم تسجيل الدفعة. رقم العملية: %1").arg(static_cast<qlonglong>(result.paymentId)));
        } catch (const std::exception& error) {
            showError(QStringLiteral("تعذر تسجيل الدفعة"), error);
        }
    }

    void showError(const QString& title, const std::exception& error) {
        QMessageBox::critical(this, title, QString::fromUtf8(error.what()));
    }

    taqsit::Database& database_;
    taqsit::BeneficiaryService beneficiaries_;
    taqsit::ContractService contracts_;
    QTableWidget* beneficiariesTable_ = nullptr;
    QTableWidget* contractsTable_ = nullptr;
    QTableWidget* installmentsTable_ = nullptr;
    QTableWidget* obligationsTable_ = nullptr;
    QPushButton* archiveButton_ = nullptr;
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
