#include "application/master_data_service.h"
#include "application/payment_service.h"
#include "application/additional_payment_service.h"
#include "domain/shortfall_treatment.h"
#include "domain/interest.h"
#include "storage/database.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QDate>
#include <QDateEdit>
#include <QComboBox>
#include <QRadioButton>
#include <QGroupBox>
#include <QDateTime>
#include <QBuffer>
#include <QTextStream>
#include <QFile>
#include <QUrl>
#include <QPixmap>
#include <QPainter>
#include <QImage>
#include <QDesktopServices>
#include <QCoreApplication>
#include <QIcon>
#include <QStyle>
#include <QFileDialog>
#include <QGridLayout>
#include <QPrinter>
#include <QPrinterInfo>
#include <QPrintDialog>
#include <QTextDocument>
#include <QPageSize>
#include <QPageLayout>
#include <QScrollArea>
#include <QFrame>
#include <QFont>
#include <QTimer>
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
#include <QMenuBar>
#include <QMenu>
#include <QAction>
#include <QCryptographicHash>
#include <QSettings>
#include <QRandomGenerator>
#include <QPushButton>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <cstdint>
#include <cmath>
#include <limits>
#include <algorithm>
#include <optional>
#include <string>
#include <stdexcept>

namespace {

QString passwordDigest(const QString& password, const QByteArray& salt) {
    QByteArray digest = salt + password.toUtf8();
    for (int i = 0; i < 120000; ++i) {
        digest = QCryptographicHash::hash(digest + salt, QCryptographicHash::Sha256);
    }
    return QString::fromLatin1(digest.toHex());
}

bool authenticateUser() {
    QSettings credentials(QStringLiteral("Taqsit"), QStringLiteral("Security"));
    for (;;) {
        const bool firstRun = credentials.value(QStringLiteral("password_hash")).toString().isEmpty();
        QDialog dialog;
        dialog.setWindowTitle(firstRun ? QStringLiteral("إعداد حساب الدخول لأول مرة")
                                       : QStringLiteral("تسجيل الدخول إلى تقسيط"));
        dialog.setLayoutDirection(Qt::RightToLeft);
        dialog.setMinimumWidth(380);
        auto* form = new QFormLayout(&dialog);
        auto* username = new QLineEdit(firstRun ? QString() : credentials.value(QStringLiteral("username")).toString(), &dialog);
        auto* password = new QLineEdit(&dialog);
        password->setEchoMode(QLineEdit::Password);
        form->addRow(QStringLiteral("اسم المستخدم"), username);
        form->addRow(firstRun ? QStringLiteral("إنشاء كلمة المرور") : QStringLiteral("كلمة المرور"), password);
        QLineEdit* confirmation = nullptr;
        if (firstRun) {
            confirmation = new QLineEdit(&dialog);
            confirmation->setEchoMode(QLineEdit::Password);
            form->addRow(QStringLiteral("تأكيد كلمة المرور"), confirmation);
        }
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok, &dialog);
        if (!firstRun) buttons->addButton(QDialogButtonBox::Cancel);
        form->addRow(buttons);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return false;

        const QString enteredUser = username->text().trimmed();
        const QString enteredPassword = password->text();
        if (enteredUser.isEmpty() || enteredPassword.isEmpty()) {
            QMessageBox::warning(nullptr, QStringLiteral("بيانات غير مكتملة"),
                                 QStringLiteral("أدخل اسم المستخدم وكلمة المرور."));
            continue;
        }
        if (firstRun) {
            if (enteredPassword.size() < 8 || enteredPassword != confirmation->text()) {
                QMessageBox::warning(nullptr, QStringLiteral("كلمة مرور غير صالحة"),
                    QStringLiteral("يجب أن تتكون كلمة المرور من 8 أحرف على الأقل وأن يتطابق التأكيد."));
                continue;
            }
            const QByteArray salt = QByteArray::number(QRandomGenerator::global()->generate64(), 16);
            credentials.setValue(QStringLiteral("username"), enteredUser);
            credentials.setValue(QStringLiteral("salt"), QString::fromLatin1(salt));
            credentials.setValue(QStringLiteral("password_hash"), passwordDigest(enteredPassword, salt));
            credentials.sync();
            if (credentials.status() != QSettings::NoError) {
                QMessageBox::critical(nullptr, QStringLiteral("خطأ"),
                                      QStringLiteral("تعذر حفظ بيانات الدخول."));
                return false;
            }
            return true;
        }

        const QByteArray salt = credentials.value(QStringLiteral("salt")).toString().toLatin1();
        const QString savedUser = credentials.value(QStringLiteral("username")).toString();
        const QString savedHash = credentials.value(QStringLiteral("password_hash")).toString();
        if (enteredUser == savedUser && passwordDigest(enteredPassword, salt) == savedHash)
            return true;

        QMessageBox::warning(nullptr, QStringLiteral("تعذر تسجيل الدخول"),
                             QStringLiteral("اسم المستخدم أو كلمة المرور غير صحيح."));
    }
}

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
        setWindowTitle(QStringLiteral("تقسيط — إدارة المبيعات بالتقسيط والتحصيل"));
        setWindowIcon(QIcon(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("assets/taqsit.ico"))));
        resize(1280, 820);
        setMinimumSize(980, 640);
        setLayoutDirection(Qt::RightToLeft);
        setStyleSheet(QStringLiteral(R"(
            QWidget { font-family: "Segoe UI", "Tahoma", sans-serif; font-size: 10pt; color: #243247; }
            QDialog, QWidget#taqsitContent { background: #f4f7fb; }
            QLabel { background: transparent; }
            QPushButton {
                background: #ffffff; color: #24415f; border: 1px solid #d7e1ec;
                border-radius: 8px; padding: 9px 15px; min-height: 20px; font-weight: 600;
            }
            QPushButton:hover { background: #eaf2fb; border-color: #9bb8d4; }
            QPushButton:pressed { background: #dce9f6; }
            QPushButton:disabled { color: #9aa8b7; background: #edf1f5; border-color: #e2e8ef; }
            QLineEdit, QComboBox, QDateEdit, QSpinBox {
                background: #ffffff; border: 1px solid #ccd8e5; border-radius: 7px;
                padding: 7px 9px; min-height: 20px; selection-background-color: #2f6f9f;
            }
            QLineEdit:focus, QComboBox:focus, QDateEdit:focus, QSpinBox:focus { border: 1px solid #3b82a8; }
            QTableWidget {
                background: #ffffff; alternate-background-color: #f6f9fc;
                border: 1px solid #dce5ee; border-radius: 8px; gridline-color: #edf1f5;
                selection-background-color: #dcecf8; selection-color: #173b59;
            }
            QTableWidget::item { padding: 7px; }
            QHeaderView::section {
                background: #eaf0f6; color: #344b63; border: 0;
                border-bottom: 1px solid #d6e0ea; padding: 9px; font-weight: 700;
            }
            QScrollArea { border: 0; background: transparent; }
            QGroupBox { border: 1px solid #dce5ee; border-radius: 10px; margin-top: 12px; padding: 12px; font-weight: 700; }
            QGroupBox::title { subcontrol-origin: margin; right: 12px; padding: 0 6px; color: #315875; }
        )"));

        auto* windowLayout = new QVBoxLayout(this);
        windowLayout->setContentsMargins(0, 0, 0, 0);
        auto* scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto* content = new QWidget(scroll);
        content->setObjectName(QStringLiteral("taqsitContent"));
        content->setLayoutDirection(Qt::RightToLeft);
        auto* root = new QVBoxLayout(content);
        root->setContentsMargins(22, 18, 22, 24);
        root->setSpacing(14);
        scroll->setWidget(content);
        windowLayout->addWidget(scroll);

        auto* brandRow = new QHBoxLayout();
        auto* logoMark = new QLabel(QStringLiteral("T"));
        logoMark->setAlignment(Qt::AlignCenter);
        logoMark->setFixedSize(48, 48);
        logoMark->setStyleSheet(QStringLiteral("font-size: 25px; font-weight: 900; color: #ffffff; background: #173b59; border: 4px solid #20a6a1; border-radius: 14px;"));
        auto* brandText = new QVBoxLayout();
        auto* brandTitle = new QLabel(QStringLiteral("تقسيط"));
        brandTitle->setStyleSheet(QStringLiteral("font-size: 25px; font-weight: 800; color: #173b59; padding: 2px 4px;"));
        auto* brandSubtitle = new QLabel(QStringLiteral("إدارة المبيعات بالتقسيط والتحصيل — لوحة العمل"));
        brandSubtitle->setStyleSheet(QStringLiteral("font-size: 10pt; color: #718096; padding: 0 4px 5px 4px;"));
        brandText->addWidget(brandTitle);
        brandText->addWidget(brandSubtitle);
        brandRow->addWidget(logoMark);
        brandRow->addLayout(brandText);
        brandRow->addStretch();
        root->addLayout(brandRow);

        dashboardLabel_ = new QLabel(this);
        dashboardLabel_->setAlignment(Qt::AlignCenter);
        dashboardLabel_->setWordWrap(true);
        dashboardLabel_->setStyleSheet(QStringLiteral(
            "font-size: 11pt; font-weight: 700; color: #173b59; padding: 15px 18px;"
            "background: #e8f1f8; border: 1px solid #d2e1ee; border-radius: 10px;"));
        root->addWidget(dashboardLabel_);
        auto* menuBar = new QMenuBar(this);
        menuBar->setNativeMenuBar(false);
        menuBar->setStyleSheet(QStringLiteral(
            "QMenuBar { background:#173b59; color:white; padding:5px 8px; font-weight:700; }"
            "QMenuBar::item { padding:8px 16px; background:transparent; border-radius:5px; }"
            "QMenuBar::item:selected { background:#285875; }"
            "QMenu { background:white; color:#243247; border:1px solid #d7e1ec; padding:5px; }"
            "QMenu::item { padding:8px 28px; } QMenu::item:selected { background:#eaf2fb; }"));
        auto* fileMenu = menuBar->addMenu(QStringLiteral("ملف"));
        auto* operationsMenu = menuBar->addMenu(QStringLiteral("عمليات"));
        auto* reportsMenu = menuBar->addMenu(QStringLiteral("التقارير والطباعة"));
        auto* settingsMenu = menuBar->addMenu(QStringLiteral("الإعدادات"));
        auto* aboutMenu = menuBar->addMenu(QStringLiteral("حول البرنامج"));
        auto* addContractAction = fileMenu->addAction(QStringLiteral("إنشاء عقد"));
        auto* backupAction = fileMenu->addAction(QStringLiteral("نسخ احتياطي / استعادة"));
        auto* addBeneficiaryAction = operationsMenu->addAction(QStringLiteral("إضافة مستفيد"));
        auto* archiveBeneficiaryAction = operationsMenu->addAction(QStringLiteral("أرشفة مستفيد"));
        auto* postPaymentAction = operationsMenu->addAction(QStringLiteral("تسجيل دفعة لقسط محدد"));
        auto* extraPaymentAction = operationsMenu->addAction(QStringLiteral("دفع دفعة إضافية للعقد"));
        auto* paymentHistoryAction = operationsMenu->addAction(QStringLiteral("سجل الدفعات وتصحيحها"));
        auto* reportsAction = reportsMenu->addAction(QStringLiteral("التقارير والطباعة"));
        auto* settingsAction = settingsMenu->addAction(QStringLiteral("الإعدادات"));
        auto* aboutAction = aboutMenu->addAction(QStringLiteral("حول البرنامج"));
        addContractAction->setIcon(style()->standardIcon(QStyle::SP_FileIcon));
        backupAction->setIcon(style()->standardIcon(QStyle::SP_DialogSaveButton));
        addBeneficiaryAction->setIcon(style()->standardIcon(QStyle::SP_FileDialogNewFolder));
        archiveBeneficiaryAction->setIcon(style()->standardIcon(QStyle::SP_TrashIcon));
        postPaymentAction->setIcon(style()->standardIcon(QStyle::SP_DialogApplyButton));
        extraPaymentAction->setIcon(style()->standardIcon(QStyle::SP_DialogYesButton));
        paymentHistoryAction->setIcon(style()->standardIcon(QStyle::SP_FileDialogDetailedView));
        reportsAction->setIcon(style()->standardIcon(QStyle::SP_FileDialogContentsView));
        settingsAction->setIcon(style()->standardIcon(QStyle::SP_ComputerIcon));
        aboutAction->setIcon(style()->standardIcon(QStyle::SP_MessageBoxInformation));
        root->addWidget(menuBar);

        auto* beneficiaryHeader = new QHBoxLayout();
        auto* beneficiaryTitle = new QLabel(QStringLiteral("01  |  المستفيدون"));
        beneficiaryTitle->setStyleSheet(QStringLiteral("font-size: 13pt; font-weight: 800; color: #315875; padding-top: 5px;"));
        auto* editBeneficiaryButton = new QPushButton(QStringLiteral("تعديل المستفيد"));
        editBeneficiaryButton->setIcon(style()->standardIcon(QStyle::SP_FileDialogDetailedView));
        beneficiaryHeader->addWidget(beneficiaryTitle);
        beneficiaryHeader->addStretch();
        beneficiaryHeader->addWidget(editBeneficiaryButton);
        root->addLayout(beneficiaryHeader);
        beneficiaryFilter_ = new QLineEdit(this);
        beneficiaryFilter_->setPlaceholderText(QStringLiteral("ابحث باسم المستفيد أو رقمه أو هاتفه..."));
        root->addWidget(beneficiaryFilter_);
        beneficiariesTable_ = makeTable(
            {QStringLiteral("الرقم"), QStringLiteral("الاسم"), QStringLiteral("الهاتف"),
             QStringLiteral("العنوان"), QStringLiteral("الحالة")});
        beneficiariesTable_->setMaximumHeight(245);
        root->addWidget(beneficiariesTable_);
        connect(editBeneficiaryButton, &QPushButton::clicked, this, [this] { editBeneficiary(); });

        auto* contractHeader = new QHBoxLayout();
        auto* contractTitle = new QLabel(QStringLiteral("02  |  عقود المستفيد المحدد"));
        contractTitle->setStyleSheet(QStringLiteral("font-size: 13pt; font-weight: 800; color: #315875; padding-top: 5px;"));
        auto* editContractButton = new QPushButton(QStringLiteral("تعديل العقد"));
        editContractButton->setIcon(style()->standardIcon(QStyle::SP_FileDialogDetailedView));
        contractHeader->addWidget(contractTitle);
        contractHeader->addStretch();
        contractHeader->addWidget(editContractButton);
        root->addLayout(contractHeader);
        contractFilter_ = new QLineEdit(this);
        contractFilter_->setPlaceholderText(QStringLiteral("ابحث في رقم العقد أو السلعة..."));
        root->addWidget(contractFilter_);
        contractsTable_ = makeTable(
            {QStringLiteral("رقم العقد"), QStringLiteral("السلعة / الخدمة"),
             QStringLiteral("السعر"), QStringLiteral("التسبيق"),
             QStringLiteral("الممول"), QStringLiteral("عدد الأقساط"), QStringLiteral("الحالة")});
        contractsTable_->setMaximumHeight(210);
        root->addWidget(contractsTable_);
        connect(editContractButton, &QPushButton::clicked, this, [this] { editContract(); });

        auto* installmentsTitle = new QLabel(QStringLiteral("03  |  جدول أقساط العقد المحدد"));
        installmentsTitle->setStyleSheet(QStringLiteral("font-size: 13pt; font-weight: 800; color: #315875; padding-top: 5px;"));
        root->addWidget(installmentsTitle);
        installmentFilter_ = new QLineEdit(this);
        installmentFilter_->setPlaceholderText(QStringLiteral("ابحث برقم القسط أو تاريخ الاستحقاق أو الحالة..."));
        root->addWidget(installmentFilter_);
        installmentsTable_ = makeTable(
            {QStringLiteral("القسط"), QStringLiteral("تاريخ الاستحقاق"),
             QStringLiteral("المبلغ"), QStringLiteral("المدفوع"), QStringLiteral("الحالة")});
        root->addWidget(installmentsTable_);

        auto* obligationActions = new QHBoxLayout;
        obligationKind_ = new QComboBox(this);
        obligationKind_->addItem(QStringLiteral("الديون المستقلة"), static_cast<int>(taqsit::ObligationKind::DeferredDebt));
        obligationKind_->addItem(QStringLiteral("المتأخرات"), static_cast<int>(taqsit::ObligationKind::Arrears));
        auto* settleButton = new QPushButton(QStringLiteral("تسديد الالتزام المحدد"));
        obligationActions->addWidget(new QLabel(QStringLiteral("عرض الالتزامات:")));
        obligationActions->addWidget(obligationKind_);
        obligationActions->addWidget(settleButton);
        obligationActions->addStretch();
        root->addLayout(obligationActions);
        obligationFilter_ = new QLineEdit(this);
        obligationFilter_->setPlaceholderText(QStringLiteral("ابحث باسم المستفيد أو رقم العقد..."));
        root->addWidget(obligationFilter_);
        obligationsTable_ = makeTable({QStringLiteral("المستفيد"), QStringLiteral("رقم العقد"),
            QStringLiteral("الأصل"), QStringLiteral("المسدد"), QStringLiteral("المتبقي"), QStringLiteral("الحالة")});
        root->addWidget(obligationsTable_);

        auto* obligationHint = new QLabel(QStringLiteral(
            "الدين المستقل: نقص أُعيد تصنيفه كدين منفصل عن جدول الأقساط.   "
            "المتأخرات: مبلغ بقي غير مسدد من قسط سابق ويُتابع في سجل المتأخرات."));
        obligationHint->setWordWrap(true);
        obligationHint->setStyleSheet(QStringLiteral("color: #718096; padding: 2px 4px;"));
        root->addWidget(obligationHint);
        obligationsSummary_ = new QLabel(this);
        obligationsSummary_->setStyleSheet(QStringLiteral("color: #315875; font-weight: 700; padding: 3px 4px;"));
        root->addWidget(obligationsSummary_);

        auto* independentHeader = new QHBoxLayout();
        auto* independentTitle = new QLabel(QStringLiteral("الديون المستقلة — خارج عقود التقسيط"));
        independentTitle->setStyleSheet(QStringLiteral("font-size: 13pt; font-weight: 800; color: #315875;"));
        auto* addIndependentDebtButton = new QPushButton(QStringLiteral("إضافة دين مستقل"));
        auto* payIndependentDebtButton = new QPushButton(QStringLiteral("تسجيل دفعة"));
        auto* printIndependentDebtsButton = new QPushButton(QStringLiteral("طباعة الديون"));
        independentHeader->addWidget(independentTitle);
        independentHeader->addStretch();
        independentHeader->addWidget(addIndependentDebtButton);
        independentHeader->addWidget(payIndependentDebtButton);
        independentHeader->addWidget(printIndependentDebtsButton);
        root->addLayout(independentHeader);
        independentDebtFilter_ = new QLineEdit(this);
        independentDebtFilter_->setPlaceholderText(QStringLiteral("ابحث باسم المدين أو وصف الدين..."));
        root->addWidget(independentDebtFilter_);
        independentDebtsTable_ = makeTable({QStringLiteral("المدين"), QStringLiteral("بيان الدين"),
            QStringLiteral("تاريخ التسجيل"), QStringLiteral("المبلغ الأصلي"),
            QStringLiteral("المسدد"), QStringLiteral("المتبقي"), QStringLiteral("الحالة")});
        independentDebtsTable_->setSelectionMode(QAbstractItemView::ExtendedSelection);
        root->addWidget(independentDebtsTable_);
        independentDebtsSummary_ = new QLabel(this);
        independentDebtsSummary_->setStyleSheet(QStringLiteral("color:#315875;font-weight:700;padding:4px;"));
        root->addWidget(independentDebtsSummary_);
        connect(obligationKind_, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this] { refreshObligations(static_cast<taqsit::ObligationKind>(obligationKind_->currentData().toInt())); });
        connect(settleButton, &QPushButton::clicked, this,
            [this] { settleObligation(static_cast<taqsit::ObligationKind>(obligationKind_->currentData().toInt())); });

        connect(addIndependentDebtButton, &QPushButton::clicked, this, [this] { addIndependentDebt(); });
        connect(payIndependentDebtButton, &QPushButton::clicked, this, [this] { postIndependentDebtPayment(); });
        connect(printIndependentDebtsButton, &QPushButton::clicked, this, [this] { printIndependentDebts(); });
        connect(independentDebtFilter_, &QLineEdit::textChanged, this, [this](const QString& value) {
            applyTableFilter(independentDebtsTable_, value, 0, 1);
        });

        connect(addBeneficiaryAction, &QAction::triggered, this, [this] { addBeneficiary(); });
        connect(archiveBeneficiaryAction, &QAction::triggered, this, [this] { archiveBeneficiary(); });
        connect(addContractAction, &QAction::triggered, this, [this] { addContract(); });
        connect(postPaymentAction, &QAction::triggered, this, [this] { postInstallmentPayment(); });
        connect(extraPaymentAction, &QAction::triggered, this, [this] { postAdditionalPayment(); });
        connect(paymentHistoryAction, &QAction::triggered, this, [this] { openPaymentHistory(); });
        connect(reportsAction, &QAction::triggered, this, [this] { openReports(); });
        connect(backupAction, &QAction::triggered, this, [this] { manageBackup(); });
        connect(settingsAction, &QAction::triggered, this, [this] { openSettings(); });
        connect(aboutAction, &QAction::triggered, this, [this] { showAbout(); });
        connect(beneficiariesTable_, &QTableWidget::itemSelectionChanged, this, [this] { refreshContracts(); });
        connect(contractsTable_, &QTableWidget::itemSelectionChanged, this, [this] { refreshInstallments(); });
        connect(beneficiaryFilter_, &QLineEdit::textChanged, this, [this](const QString& value) {
            applyTableFilter(beneficiariesTable_, value, 0, 2);
        });
        connect(contractFilter_, &QLineEdit::textChanged, this, [this](const QString& value) {
            applyTableFilter(contractsTable_, value, 0, 1);
        });
        connect(installmentFilter_, &QLineEdit::textChanged, this, [this](const QString& value) {
            applyTableFilter(installmentsTable_, value, 0, 4);
        });
        connect(obligationFilter_, &QLineEdit::textChanged, this, [this](const QString& value) {
            applyTableFilter(obligationsTable_, value, 0, 1);
        });

        // Separate fixed navigation/actions from the working tables. Each section
        // is now a tab, so users no longer scroll through the entire application.
        auto* topPanel = new QWidget(this);
        topPanel->setLayoutDirection(Qt::RightToLeft);
        auto* topLayout = new QVBoxLayout(topPanel);
        topLayout->setContentsMargins(18, 12, 18, 8);
        topLayout->setSpacing(8);
        const auto reparentLayoutWidgets = [](auto&& self, QLayout* layout, QWidget* page) -> void {
            for (int index = 0; index < layout->count(); ++index) {
                QLayoutItem* child = layout->itemAt(index);
                if (child->widget()) child->widget()->setParent(page);
                else if (child->layout()) self(self, child->layout(), page);
            }
        };
        const auto moveRootItem = [root, &reparentLayoutWidgets](QVBoxLayout* destination, QWidget* page) {
            QLayoutItem* item = root->takeAt(0);
            if (!item) return;
            if (item->layout()) {
                reparentLayoutWidgets(reparentLayoutWidgets, item->layout(), page);
                destination->addLayout(item->layout());
                // A nested QLayout is itself the QLayoutItem; do not delete it
                // after transferring ownership to the destination layout.
            } else if (item->widget()) {
                item->widget()->setParent(page);
                destination->addWidget(item->widget());
                delete item;
            } else {
                delete item;
            }
        };
        moveRootItem(topLayout, topPanel); // brand row
        moveRootItem(topLayout, topPanel); // dashboard summary
        moveRootItem(topLayout, topPanel); // fixed menu bar

        auto* quickActions = new QHBoxLayout();
        const auto addQuickAction = [topPanel, quickActions](const QString& caption, QAction* action) {
            auto* button = new QPushButton(caption, topPanel);
            button->setIcon(action->icon());
            QObject::connect(button, &QPushButton::clicked, action, &QAction::trigger);
            quickActions->addWidget(button);
        };
        addQuickAction(QStringLiteral("مستفيد جديد"), addBeneficiaryAction);
        addQuickAction(QStringLiteral("عقد جديد"), addContractAction);
        addQuickAction(QStringLiteral("تسجيل دفعة"), postPaymentAction);
        addQuickAction(QStringLiteral("سجل الدفعات"), paymentHistoryAction);
        addQuickAction(QStringLiteral("التقارير"), reportsAction);
        quickActions->addStretch();
        topLayout->addLayout(quickActions);

        auto* tabs = new QTabWidget(this);
        tabs->setLayoutDirection(Qt::RightToLeft);
        tabs->setDocumentMode(true);
        auto* beneficiariesPage = new QWidget(tabs);
        auto* beneficiariesLayout = new QVBoxLayout(beneficiariesPage);
        beneficiariesLayout->setContentsMargins(18, 14, 18, 18);
        beneficiariesLayout->setSpacing(10);
        for (int i = 0; i < 3; ++i) moveRootItem(beneficiariesLayout, beneficiariesPage);

        auto* contractsPage = new QWidget(tabs);
        auto* contractsLayout = new QVBoxLayout(contractsPage);
        contractsLayout->setContentsMargins(18, 14, 18, 18);
        contractsLayout->setSpacing(10);
        for (int i = 0; i < 6; ++i) moveRootItem(contractsLayout, contractsPage);

        auto* obligationsPage = new QWidget(tabs);
        auto* obligationsLayout = new QVBoxLayout(obligationsPage);
        obligationsLayout->setContentsMargins(18, 14, 18, 18);
        obligationsLayout->setSpacing(10);
        for (int i = 0; i < 5; ++i) moveRootItem(obligationsLayout, obligationsPage);

        auto* independentDebtsPage = new QWidget(tabs);
        auto* independentDebtsLayout = new QVBoxLayout(independentDebtsPage);
        independentDebtsLayout->setContentsMargins(18, 14, 18, 18);
        independentDebtsLayout->setSpacing(10);
        while (root->count() > 0) moveRootItem(independentDebtsLayout, independentDebtsPage);

        tabs->addTab(beneficiariesPage, style()->standardIcon(QStyle::SP_DirHomeIcon), QStringLiteral("المستفيدون"));
        tabs->addTab(contractsPage, style()->standardIcon(QStyle::SP_FileDialogDetailedView), QStringLiteral("العقود والأقساط"));
        tabs->addTab(obligationsPage, style()->standardIcon(QStyle::SP_MessageBoxWarning), QStringLiteral("الديون والمتأخرات"));
        tabs->addTab(independentDebtsPage, style()->standardIcon(QStyle::SP_DialogOpenButton), QStringLiteral("الديون المستقلة"));

        windowLayout->removeWidget(scroll);
        QWidget* oldContent = scroll->takeWidget();
        if (oldContent) oldContent->deleteLater();
        scroll->deleteLater();
        windowLayout->addWidget(topPanel);
        windowLayout->addWidget(tabs, 1);

        refreshBeneficiaries();
        refreshObligations(taqsit::ObligationKind::DeferredDebt);
        refreshIndependentDebts();
        refreshDashboard();
        // Refresh once the window has entered the event loop; this avoids a stale
        // first paint of the obligations table on some Windows Qt builds.
        QTimer::singleShot(0, this, [this] {
            refreshObligations(static_cast<taqsit::ObligationKind>(obligationKind_->currentData().toInt()));
        });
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

    void applyTableFilter(QTableWidget* table, const QString& text, int firstColumn, int lastColumn) {
        const QString needle = text.trimmed();
        for (int row = 0; row < table->rowCount(); ++row) {
            bool matches = needle.isEmpty();
            for (int column = firstColumn; !matches && column <= lastColumn; ++column) {
                const auto* cell = table->item(row, column);
                if (cell && cell->text().contains(needle, Qt::CaseInsensitive)) matches = true;
            }
            table->setRowHidden(row, !matches);
        }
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
            contractsTable_->setRowCount(0);
            installmentsTable_->setRowCount(0);
            applyTableFilter(beneficiariesTable_, beneficiaryFilter_->text(), 0, 2);
        } catch (const std::exception& error) {
            showError(QStringLiteral("تعذر تحميل المستفيدين"), error);
        }
    }

    void refreshContracts() {
        const auto beneficiaryId = selectedId(beneficiariesTable_);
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
            applyTableFilter(contractsTable_, contractFilter_->text(), 0, 1);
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
                installmentsTable_->setItem(row, 4, new QTableWidgetItem(statusText(item.status)));
            }
            if (!rows.empty()) installmentsTable_->setCurrentCell(0, 0);
            applyTableFilter(installmentsTable_, installmentFilter_->text(), 0, 4);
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
            refreshDashboard();
        } catch (const std::exception& error) { showError(QStringLiteral("تعذر الحفظ"), error); }
    }

    void editBeneficiary() {
        const auto id = selectedId(beneficiariesTable_);
        const int row = beneficiariesTable_->currentRow();
        if (id <= 0 || row < 0) {
            QMessageBox::information(this, QStringLiteral("اختر مستفيداً"), QStringLiteral("حدد المستفيد الذي تريد تصحيح بياناته."));
            return;
        }
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("تصحيح بيانات المستفيد"));
        dialog.setLayoutDirection(Qt::RightToLeft);
        auto* form = new QFormLayout(&dialog);
        auto* name = new QLineEdit(beneficiariesTable_->item(row, 1)->text(), &dialog);
        auto* phone = new QLineEdit(beneficiariesTable_->item(row, 2)->text(), &dialog);
        auto* address = new QLineEdit(beneficiariesTable_->item(row, 3)->text(), &dialog);
        form->addRow(QStringLiteral("الاسم الكامل *"), name);
        form->addRow(QStringLiteral("رقم الهاتف"), phone);
        form->addRow(QStringLiteral("العنوان"), address);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
        form->addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        try {
            beneficiaries_.update(id, name->text().trimmed().toStdString(),
                phone->text().trimmed().toStdString(), address->text().trimmed().toStdString());
            refreshBeneficiaries();
            for (int i = 0; i < beneficiariesTable_->rowCount(); ++i) {
                if (beneficiariesTable_->item(i, 0)->data(Qt::UserRole).toLongLong() == id) {
                    beneficiariesTable_->selectRow(i);
                    break;
                }
            }
            refreshDashboard();
            QMessageBox::information(this, QStringLiteral("تم التصحيح"), QStringLiteral("تم تحديث بيانات المستفيد مع حفظ أثر التعديل في سجل التدقيق."));
        } catch (const std::exception& error) { showError(QStringLiteral("تعذر تعديل المستفيد"), error); }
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
        dialog.setWindowTitle(QStringLiteral("إنشاء عقد بعناصر متعددة"));
        dialog.setMinimumWidth(760);
        dialog.setLayoutDirection(Qt::RightToLeft);
        auto* layout = new QVBoxLayout(&dialog);
        auto* hint = new QLabel(QStringLiteral("أضف كل سلعة أو خدمة وسعرها الأصلي ونسبة فائدة التقسيط. يحسب سعر البيع تلقائياً."), &dialog);
        hint->setWordWrap(true);
        layout->addWidget(hint);
        auto* items = new QTableWidget(0, 4, &dialog);
        items->setHorizontalHeaderLabels({QStringLiteral("السلعة / الخدمة"), QStringLiteral("السعر الأصلي (دج)"), QStringLiteral("الفائدة %"), QStringLiteral("سعر البيع (دج)")});
        items->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        items->setLayoutDirection(Qt::RightToLeft);
        layout->addWidget(items);
        auto* itemActions = new QHBoxLayout();
        auto* addItem = new QPushButton(QStringLiteral("إضافة عنصر"), &dialog);
        auto* removeItem = new QPushButton(QStringLiteral("حذف العنصر المحدد"), &dialog);
        itemActions->addWidget(addItem);
        itemActions->addWidget(removeItem);
        layout->addLayout(itemActions);
        auto* totalLabel = new QLabel(QStringLiteral("إجمالي العناصر: 0 دج"), &dialog);
        layout->addWidget(totalLabel);
        auto* form = new QFormLayout();
        auto* down = new QLineEdit(QStringLiteral("0"), &dialog);
        auto* count = new QSpinBox(&dialog);
        count->setRange(1, 600);
        count->setValue(12);
        auto* firstDue = new QDateEdit(QDate::currentDate().addMonths(1), &dialog);
        firstDue->setCalendarPopup(true);
        firstDue->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
        form->addRow(QStringLiteral("التسبيق (دج)"), down);
        form->addRow(QStringLiteral("عدد الأقساط الشهرية"), count);
        form->addRow(QStringLiteral("تاريخ أول استحقاق"), firstDue);
        layout->addLayout(form);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
        layout->addWidget(buttons);
        const auto defaultRate = database_.scalarInt("SELECT CAST(COALESCE((SELECT value FROM settings WHERE key='default_interest_rate_basis_points'),'0') AS INTEGER);");
        const auto addRow = [items, defaultRate] {
            const QSignalBlocker blocker(items);
            const int row = items->rowCount();
            items->insertRow(row);
            items->setItem(row, 0, new QTableWidgetItem());
            items->setItem(row, 1, new QTableWidgetItem(QStringLiteral("0")));
            items->setItem(row, 2, new QTableWidgetItem(QString::number(defaultRate / 100.0, 'f', 2)));
            items->setItem(row, 3, new QTableWidgetItem(QStringLiteral("0")));
            items->item(row, 3)->setFlags(items->item(row, 3)->flags() & ~Qt::ItemIsEditable);
        };
        const auto recalculate = [items, totalLabel] {
            const QSignalBlocker blocker(items);
            std::int64_t total = 0;
            for (int row = 0; row < items->rowCount(); ++row) {
                bool priceOk = false, rateOk = false;
                const auto price = items->item(row, 1)->text().toLongLong(&priceOk);
                const auto rate = items->item(row, 2)->text().toDouble(&rateOk);
                if (!priceOk || !rateOk || price < 0 || rate < 0 || rate > 1000) {
                    items->item(row, 3)->setText(QStringLiteral("—"));
                    continue;
                }
                const auto basisPoints = static_cast<std::int32_t>(std::llround(rate * 100.0));
                try {
                    const auto sale = taqsit::calculateInstallmentSalePrice(taqsit::Money(price), basisPoints).dinars();
                    items->item(row, 3)->setText(QString::number(sale));
                    if (sale > 0 && total <= INT64_MAX - sale) total += sale;
                } catch (...) { items->item(row, 3)->setText(QStringLiteral("—")); }
            }
            totalLabel->setText(QStringLiteral("إجمالي العناصر: ") + moneyText(taqsit::Money(total)));
        };
        connect(addItem, &QPushButton::clicked, &dialog, [addRow, recalculate] { addRow(); recalculate(); });
        connect(removeItem, &QPushButton::clicked, &dialog, [items, recalculate] {
            if (items->currentRow() >= 0) items->removeRow(items->currentRow());
            recalculate();
        });
        connect(items, &QTableWidget::itemChanged, &dialog, [recalculate](QTableWidgetItem*) { recalculate(); });
        addRow();
        recalculate();
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        try {
            std::vector<taqsit::ContractItemInput> lines;
            for (int row = 0; row < items->rowCount(); ++row) {
                const auto description = items->item(row, 0)->text().trimmed();
                bool priceOk = false, rateOk = false;
                const auto price = items->item(row, 1)->text().toLongLong(&priceOk);
                const auto rate = items->item(row, 2)->text().toDouble(&rateOk);
                if (description.isEmpty() || !priceOk || price <= 0 || !rateOk || rate < 0 || rate > 1000)
                    throw std::invalid_argument("يرجى إدخال اسم وسعر صحيح ونسبة فائدة من 0 إلى 1000 لكل عنصر.");
                lines.push_back({description.toStdString(), taqsit::Money(price),
                    static_cast<std::int32_t>(std::llround(rate * 100.0))});
            }
            if (lines.empty()) throw std::invalid_argument("أضف عنصراً واحداً على الأقل.");
            const auto downAmount = readAmount(down, QStringLiteral("التسبيق"));
            const auto date = firstDue->date();
            taqsit::NewContract request{beneficiaryId, QStringLiteral("عقد متعدد العناصر").toStdString(),
                taqsit::Money(0), taqsit::Money(downAmount), count->value(),
                taqsit::Date{date.year(), date.month(), date.day()}, lines};
            const auto record = contracts_.create(request);
            refreshContracts();
            refreshDashboard();
            QMessageBox::information(this, QStringLiteral("تم إنشاء العقد"),
                QStringLiteral("رقم العقد: ") + QString::fromStdString(record.contractNumber));
        } catch (const std::exception& error) { showError(QStringLiteral("تعذر إنشاء العقد"), error); }
    }

    void editContract() {
        const auto contractId = selectedId(contractsTable_);
        const auto beneficiaryId = selectedId(beneficiariesTable_);
        if (contractId <= 0 || beneficiaryId <= 0) {
            QMessageBox::information(this, QStringLiteral("اختر عقداً"), QStringLiteral("حدد العقد الذي تريد تصحيح بياناته."));
            return;
        }

        sqlite3_stmt* contractQuery = nullptr;
        if (sqlite3_prepare_v2(database_.handle(),
            "SELECT down_payment_dzd,installment_count,first_due_date FROM contracts WHERE id=?",
            -1, &contractQuery, nullptr) != SQLITE_OK)
            throw std::runtime_error(sqlite3_errmsg(database_.handle()));
        sqlite3_bind_int64(contractQuery, 1, contractId);
        if (sqlite3_step(contractQuery) != SQLITE_ROW) {
            sqlite3_finalize(contractQuery);
            QMessageBox::warning(this, QStringLiteral("تعذر التعديل"), QStringLiteral("لم يتم العثور على العقد."));
            return;
        }
        const auto oldDown = sqlite3_column_int64(contractQuery, 0);
        const auto oldCount = sqlite3_column_int(contractQuery, 1);
        const auto dueText = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(contractQuery, 2)));
        sqlite3_finalize(contractQuery);

        const auto movementCount = database_.scalarInt(
            "SELECT (SELECT COUNT(*) FROM payments WHERE contract_id=" + std::to_string(contractId) + ")"
            " + (SELECT COUNT(*) FROM additional_payments WHERE contract_id=" + std::to_string(contractId) + ")"
            " + (SELECT COUNT(*) FROM shortfall_events e JOIN installments i ON i.id=e.source_installment_id WHERE i.contract_id=" + std::to_string(contractId) + ")"
            " + (SELECT COUNT(*) FROM installment_adjustments a JOIN installments i ON i.id=a.installment_id WHERE i.contract_id=" + std::to_string(contractId) + ")"
            " + (SELECT COUNT(*) FROM installments WHERE contract_id=" + std::to_string(contractId) + " AND paid_amount_dzd>0);");

        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("تصحيح بيانات العقد"));
        dialog.setMinimumWidth(820);
        dialog.setLayoutDirection(Qt::RightToLeft);
        auto* layout = new QVBoxLayout(&dialog);
        auto* hint = new QLabel(movementCount > 0
            ? QStringLiteral("هذا العقد مرتبط بحركات مالية. يمكنك تصحيح أسماء السلع والخدمات فقط؛ المبالغ وجدول الأقساط محمية للحفاظ على السجل المحاسبي.")
            : QStringLiteral("يمكنك تصحيح عناصر العقد وأسعاره والتسبيق وعدد الأقساط وتاريخ أول استحقاق. سيُعاد إنشاء جدول الأقساط لأن العقد لا يحتوي على حركات مالية."), &dialog);
        hint->setWordWrap(true);
        hint->setStyleSheet(QStringLiteral("color:#315875;background:#eaf2f8;border:1px solid #d7e4ef;border-radius:8px;padding:10px;"));
        layout->addWidget(hint);
        auto* items = new QTableWidget(0, 4, &dialog);
        items->setHorizontalHeaderLabels({QStringLiteral("السلعة / الخدمة"), QStringLiteral("السعر الأصلي (دج)"), QStringLiteral("الفائدة %"), QStringLiteral("سعر البيع (دج)")});
        items->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        items->setLayoutDirection(Qt::RightToLeft);
        layout->addWidget(items);
        auto* itemActions = new QHBoxLayout();
        auto* addItem = new QPushButton(QStringLiteral("إضافة عنصر"), &dialog);
        auto* removeItem = new QPushButton(QStringLiteral("حذف العنصر المحدد"), &dialog);
        addItem->setIcon(style()->standardIcon(QStyle::SP_FileDialogNewFolder));
        removeItem->setIcon(style()->standardIcon(QStyle::SP_TrashIcon));
        itemActions->addWidget(addItem);
        itemActions->addWidget(removeItem);
        layout->addLayout(itemActions);
        auto* totalLabel = new QLabel(&dialog);
        layout->addWidget(totalLabel);
        auto* form = new QFormLayout();
        auto* down = new QLineEdit(QString::number(static_cast<qlonglong>(oldDown)), &dialog);
        auto* count = new QSpinBox(&dialog);
        count->setRange(1, 600);
        count->setValue(oldCount);
        auto* firstDue = new QDateEdit(QDate::fromString(dueText, Qt::ISODate), &dialog);
        firstDue->setCalendarPopup(true);
        firstDue->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
        form->addRow(QStringLiteral("التسبيق (دج)"), down);
        form->addRow(QStringLiteral("عدد الأقساط الشهرية"), count);
        form->addRow(QStringLiteral("تاريخ أول استحقاق"), firstDue);
        layout->addLayout(form);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
        layout->addWidget(buttons);

        sqlite3_stmt* itemQuery = nullptr;
        if (sqlite3_prepare_v2(database_.handle(),
            "SELECT description,original_price_dzd,interest_rate_basis_points FROM contract_items WHERE contract_id=? ORDER BY line_number",
            -1, &itemQuery, nullptr) != SQLITE_OK)
            throw std::runtime_error(sqlite3_errmsg(database_.handle()));
        sqlite3_bind_int64(itemQuery, 1, contractId);
        while (sqlite3_step(itemQuery) == SQLITE_ROW) {
            const int row = items->rowCount();
            items->insertRow(row);
            const auto description = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(itemQuery, 0)));
            const auto price = sqlite3_column_int64(itemQuery, 1);
            const auto rate = sqlite3_column_int64(itemQuery, 2);
            items->setItem(row, 0, new QTableWidgetItem(description));
            items->setItem(row, 1, new QTableWidgetItem(QString::number(static_cast<qlonglong>(price))));
            items->setItem(row, 2, new QTableWidgetItem(QString::number(rate / 100.0, 'f', 2)));
            items->setItem(row, 3, new QTableWidgetItem());
            items->item(row, 3)->setFlags(items->item(row, 3)->flags() & ~Qt::ItemIsEditable);
            if (movementCount > 0) {
                items->item(row, 1)->setFlags(items->item(row, 1)->flags() & ~Qt::ItemIsEditable);
                items->item(row, 2)->setFlags(items->item(row, 2)->flags() & ~Qt::ItemIsEditable);
            }
        }
        sqlite3_finalize(itemQuery);

        const auto recalculate = [items, totalLabel] {
            const QSignalBlocker blocker(items);
            std::int64_t total = 0;
            for (int row = 0; row < items->rowCount(); ++row) {
                bool priceOk = false, rateOk = false;
                const auto price = items->item(row, 1)->text().toLongLong(&priceOk);
                const auto rate = items->item(row, 2)->text().toDouble(&rateOk);
                if (!priceOk || !rateOk || price < 0 || rate < 0 || rate > 1000) {
                    items->item(row, 3)->setText(QStringLiteral("—"));
                    continue;
                }
                const auto basisPoints = static_cast<std::int32_t>(std::llround(rate * 100.0));
                try {
                    const auto sale = taqsit::calculateInstallmentSalePrice(taqsit::Money(price), basisPoints).dinars();
                    items->item(row, 3)->setText(QString::number(sale));
                    if (sale > 0 && total <= INT64_MAX - sale) total += sale;
                } catch (...) { items->item(row, 3)->setText(QStringLiteral("—")); }
            }
            totalLabel->setText(QStringLiteral("إجمالي العقد: ") + moneyText(taqsit::Money(total)));
        };
        const auto addRow = [items] {
            const int row = items->rowCount();
            items->insertRow(row);
            items->setItem(row, 0, new QTableWidgetItem());
            items->setItem(row, 1, new QTableWidgetItem(QStringLiteral("0")));
            items->setItem(row, 2, new QTableWidgetItem(QStringLiteral("0.00")));
            items->setItem(row, 3, new QTableWidgetItem(QStringLiteral("0")));
            items->item(row, 3)->setFlags(items->item(row, 3)->flags() & ~Qt::ItemIsEditable);
        };
        connect(addItem, &QPushButton::clicked, &dialog, [addRow, recalculate, movementCount] {
            if (movementCount > 0) return;
            addRow(); recalculate();
        });
        connect(removeItem, &QPushButton::clicked, &dialog, [items, recalculate, movementCount] {
            if (movementCount > 0) return;
            if (items->currentRow() >= 0) items->removeRow(items->currentRow());
            recalculate();
        });
        connect(items, &QTableWidget::itemChanged, &dialog, [recalculate](QTableWidgetItem*) { recalculate(); });
        if (movementCount > 0) {
            addItem->setEnabled(false);
            removeItem->setEnabled(false);
            down->setEnabled(false);
            count->setEnabled(false);
            firstDue->setEnabled(false);
        }
        recalculate();
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;

        try {
            std::vector<taqsit::ContractItemInput> lines;
            for (int row = 0; row < items->rowCount(); ++row) {
                const auto description = items->item(row, 0)->text().trimmed();
                bool priceOk = false, rateOk = false;
                const auto price = items->item(row, 1)->text().toLongLong(&priceOk);
                const auto rate = items->item(row, 2)->text().toDouble(&rateOk);
                if (description.isEmpty() || !priceOk || price <= 0 || !rateOk || rate < 0 || rate > 1000)
                    throw std::invalid_argument("يرجى إدخال اسم وسعر صحيح ونسبة فائدة من 0 إلى 1000 لكل عنصر.");
                lines.push_back({description.toStdString(), taqsit::Money(price),
                    static_cast<std::int32_t>(std::llround(rate * 100.0))});
            }
            if (lines.empty()) throw std::invalid_argument("يجب أن يحتوي العقد على عنصر واحد على الأقل.");
            const auto date = firstDue->date();
            contracts_.update(contractId, taqsit::NewContract{beneficiaryId, "", taqsit::Money(0),
                taqsit::Money(readAmount(down, QStringLiteral("التسبيق"))), count->value(),
                taqsit::Date{date.year(), date.month(), date.day()}, lines});
            refreshContracts();
            for (int i = 0; i < contractsTable_->rowCount(); ++i) {
                if (contractsTable_->item(i, 0)->data(Qt::UserRole).toLongLong() == contractId) {
                    contractsTable_->selectRow(i);
                    break;
                }
            }
            refreshDashboard();
            QMessageBox::information(this, QStringLiteral("تم التصحيح"), QStringLiteral("تم تحديث العقد وحفظ أثر التعديل في سجل التدقيق."));
        } catch (const std::exception& error) { showError(QStringLiteral("تعذر تعديل العقد"), error); }
    }

    void refreshObligations(taqsit::ObligationKind kind) {
        try {
            taqsit::PaymentService payments(database_);
            const auto rows = payments.listObligations(kind);
            obligationsTable_->clearSelection();
            obligationsTable_->setRowCount(static_cast<int>(rows.size()));
            std::int64_t outstandingTotal = 0;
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
                outstandingTotal += item.outstandingAmount.dinars();
            }
            applyTableFilter(obligationsTable_, obligationFilter_->text(), 0, 1);
            const QString kindLabel = kind == taqsit::ObligationKind::DeferredDebt
                ? QStringLiteral("الديون المستقلة") : QStringLiteral("المتأخرات");
            obligationsSummary_->setText(QStringLiteral("%1: %2 سجلّاً  |  إجمالي الرصيد المتبقي: %3")
                .arg(kindLabel).arg(rows.size()).arg(moneyText(taqsit::Money(outstandingTotal))));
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
            refreshDashboard();
            QMessageBox::information(this, QStringLiteral("تم التسديد"),
                QStringLiteral("تم تسجيل التسديد. رقم العملية: %1\\nالرصيد المتبقي: %2")
                    .arg(static_cast<qlonglong>(result.paymentId)).arg(moneyText(result.outstandingAfter)));
        } catch (const std::exception& error) {
            showError(QStringLiteral("تعذر تسجيل التسديد"), error);
        }
    }


    void refreshIndependentDebts() {
        sqlite3_stmt* statement = nullptr;
        const char* sql =
            "SELECT d.id,d.debtor_name,d.description,d.created_at,d.original_amount_dzd,d.status,"
            "COALESCE((SELECT SUM(p.amount_dzd) FROM independent_debt_payments p WHERE p.debt_id=d.id),0) "
            "FROM independent_debts d ORDER BY d.id DESC";
        if (sqlite3_prepare_v2(database_.handle(), sql, -1, &statement, nullptr) != SQLITE_OK)
            throw std::runtime_error(sqlite3_errmsg(database_.handle()));
        independentDebtsTable_->setRowCount(0);
        std::int64_t totalRemaining = 0, totalOriginal = 0, totalPaid = 0;
        int row = 0;
        while (sqlite3_step(statement) == SQLITE_ROW) {
            const auto id = sqlite3_column_int64(statement, 0);
            const auto textAt = [statement](int col) {
                const auto* value = sqlite3_column_text(statement, col);
                return QString::fromUtf8(value ? reinterpret_cast<const char*>(value) : "");
            };
            const auto original = sqlite3_column_int64(statement, 4);
            const auto paid = sqlite3_column_int64(statement, 6);
            const auto remaining = qMax<qlonglong>(0, original - paid);
            independentDebtsTable_->insertRow(row);
            auto* debtor = new QTableWidgetItem(textAt(1));
            debtor->setData(Qt::UserRole, static_cast<qlonglong>(id));
            independentDebtsTable_->setItem(row, 0, debtor);
            independentDebtsTable_->setItem(row, 1, new QTableWidgetItem(textAt(2)));
            independentDebtsTable_->setItem(row, 2, new QTableWidgetItem(textAt(3)));
            independentDebtsTable_->setItem(row, 3, new QTableWidgetItem(moneyText(taqsit::Money(original))));
            independentDebtsTable_->setItem(row, 4, new QTableWidgetItem(moneyText(taqsit::Money(paid))));
            auto* balance = new QTableWidgetItem(moneyText(taqsit::Money(remaining)));
            balance->setData(Qt::UserRole, remaining);
            independentDebtsTable_->setItem(row, 5, balance);
            independentDebtsTable_->setItem(row, 6, new QTableWidgetItem(remaining == 0
                ? QStringLiteral("مسدد") : QStringLiteral("مفتوح")));
            totalOriginal += original; totalPaid += paid; totalRemaining += remaining;
            ++row;
        }
        sqlite3_finalize(statement);
        applyTableFilter(independentDebtsTable_, independentDebtFilter_->text(), 0, 1);
        independentDebtsSummary_->setText(QStringLiteral("عدد الديون: %1 | الأصل: %2 | المسدد: %3 | المتبقي: %4")
            .arg(row).arg(moneyText(taqsit::Money(totalOriginal)))
            .arg(moneyText(taqsit::Money(totalPaid))).arg(moneyText(taqsit::Money(totalRemaining))));
    }

    void addIndependentDebt() {
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("إضافة دين مستقل"));
        dialog.setLayoutDirection(Qt::RightToLeft);
        auto* form = new QFormLayout(&dialog);
        auto* debtor = new QLineEdit(&dialog);
        auto* description = new QLineEdit(&dialog);
        auto* amount = new QLineEdit(&dialog);
        auto* date = new QDateEdit(QDate::currentDate(), &dialog);
        date->setCalendarPopup(true);
        date->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
        auto* notes = new QLineEdit(&dialog);
        form->addRow(QStringLiteral("اسم المدين *"), debtor);
        form->addRow(QStringLiteral("بيان الدين *"), description);
        form->addRow(QStringLiteral("المبلغ الأصلي (دج) *"), amount);
        form->addRow(QStringLiteral("تاريخ الدين"), date);
        form->addRow(QStringLiteral("ملاحظات"), notes);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
        form->addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        try {
            const auto name = debtor->text().trimmed(), detail = description->text().trimmed();
            const auto value = readAmount(amount, QStringLiteral("المبلغ"));
            if (name.isEmpty() || detail.isEmpty() || value <= 0)
                throw std::invalid_argument("اسم المدين وبيان الدين ومبلغ أكبر من صفر مطلوبة.");
            sqlite3_stmt* statement = nullptr;
            const char* sql = "INSERT INTO independent_debts(debtor_name,description,original_amount_dzd,created_at,notes) VALUES(?,?,?,?,?)";
            if (sqlite3_prepare_v2(database_.handle(), sql, -1, &statement, nullptr) != SQLITE_OK)
                throw std::runtime_error(sqlite3_errmsg(database_.handle()));
            const auto bindText = [statement](int index, const QString& value) {
                const auto bytes = value.toUtf8();
                sqlite3_bind_text(statement, index, bytes.constData(), bytes.size(), SQLITE_TRANSIENT);
            };
            bindText(1, name); bindText(2, detail); sqlite3_bind_int64(statement, 3, value);
            bindText(4, date->date().toString(Qt::ISODate)); bindText(5, notes->text().trimmed());
            const int result = sqlite3_step(statement); sqlite3_finalize(statement);
            if (result != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(database_.handle()));
            refreshIndependentDebts();
            QMessageBox::information(this, QStringLiteral("تم التسجيل"), QStringLiteral("تمت إضافة الدين المستقل."));
        } catch (const std::exception& error) { showError(QStringLiteral("تعذر إضافة الدين"), error); }
    }

    void postIndependentDebtPayment() {
        const int row = independentDebtsTable_->currentRow();
        if (row < 0 || !independentDebtsTable_->item(row, 0)) {
            QMessageBox::information(this, QStringLiteral("اختر ديناً"), QStringLiteral("حدد الدين المراد تسجيل دفعة له."));
            return;
        }
        const auto id = independentDebtsTable_->item(row, 0)->data(Qt::UserRole).toLongLong();
        const auto remaining = independentDebtsTable_->item(row, 5)->data(Qt::UserRole).toLongLong();
        if (remaining <= 0) {
            QMessageBox::information(this, QStringLiteral("دين مسدد"), QStringLiteral("هذا الدين مسدد بالكامل."));
            return;
        }
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("دفعة على دين مستقل"));
        dialog.setLayoutDirection(Qt::RightToLeft);
        auto* form = new QFormLayout(&dialog);
        auto* amount = new QLineEdit(&dialog);
        auto* receipt = new QLineEdit(QStringLiteral("ID-%1").arg(QDateTime::currentDateTime().toString("yyyyMMddHHmmss")), &dialog);
        auto* date = new QDateEdit(QDate::currentDate(), &dialog);
        date->setCalendarPopup(true); date->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
        auto* method = new QComboBox(&dialog);
        method->addItem(QStringLiteral("نقداً"), QStringLiteral("cash"));
        method->addItem(QStringLiteral("تحويل"), QStringLiteral("transfer"));
        method->addItem(QStringLiteral("شيك"), QStringLiteral("cheque"));
        auto* notes = new QLineEdit(&dialog);
        form->addRow(QStringLiteral("المتبقي"), new QLabel(moneyText(taqsit::Money(remaining))));
        form->addRow(QStringLiteral("مبلغ الدفعة (دج)"), amount);
        form->addRow(QStringLiteral("رقم الوصل"), receipt);
        form->addRow(QStringLiteral("التاريخ"), date);
        form->addRow(QStringLiteral("طريقة الدفع"), method);
        form->addRow(QStringLiteral("ملاحظات"), notes);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
        form->addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        try {
            const auto value = readAmount(amount, QStringLiteral("مبلغ الدفعة"));
            if (value <= 0 || value > remaining) throw std::invalid_argument("يجب أن تكون الدفعة أكبر من صفر ولا تتجاوز المتبقي.");
            if (receipt->text().trimmed().isEmpty()) throw std::invalid_argument("رقم الوصل مطلوب.");
            sqlite3_stmt* statement = nullptr;
            const char* sql = "INSERT INTO independent_debt_payments(debt_id,receipt_number,paid_at,amount_dzd,payment_method,notes) VALUES(?,?,?,?,?,?)";
            if (sqlite3_prepare_v2(database_.handle(), sql, -1, &statement, nullptr) != SQLITE_OK)
                throw std::runtime_error(sqlite3_errmsg(database_.handle()));
            const auto bindText = [statement](int index, const QString& value) {
                const auto bytes = value.toUtf8();
                sqlite3_bind_text(statement, index, bytes.constData(), bytes.size(), SQLITE_TRANSIENT);
            };
            sqlite3_bind_int64(statement, 1, id); bindText(2, receipt->text().trimmed());
            bindText(3, date->date().toString(Qt::ISODate)); sqlite3_bind_int64(statement, 4, value);
            bindText(5, method->currentData().toString()); bindText(6, notes->text().trimmed());
            const int result = sqlite3_step(statement); sqlite3_finalize(statement);
            if (result != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(database_.handle()));
            sqlite3_stmt* updateStatus = nullptr;
            const char* statusSql = "UPDATE independent_debts SET status=CASE WHEN (SELECT COALESCE(SUM(amount_dzd),0) FROM independent_debt_payments WHERE debt_id=independent_debts.id)>=original_amount_dzd THEN 'settled' ELSE 'open' END WHERE id=?";
            if (sqlite3_prepare_v2(database_.handle(), statusSql, -1, &updateStatus, nullptr) == SQLITE_OK) {
                sqlite3_bind_int64(updateStatus, 1, id);
                sqlite3_step(updateStatus);
                sqlite3_finalize(updateStatus);
            }
            refreshIndependentDebts();
            QMessageBox::information(this, QStringLiteral("تم تسجيل الدفعة"),
                QStringLiteral("تم تسجيل الدفعة. المتبقي: %1").arg(moneyText(taqsit::Money(remaining - value))));
        } catch (const std::exception& error) { showError(QStringLiteral("تعذر تسجيل الدفعة"), error); }
    }

    void printIndependentDebts() {
        const auto selected = independentDebtsTable_->selectionModel()->selectedRows();
        const bool selectedOnly = !selected.isEmpty();
        QString rowsHtml;
        std::int64_t originalTotal = 0, paidTotal = 0, remainingTotal = 0;
        sqlite3_stmt* debt = nullptr;
        sqlite3_stmt* payment = nullptr;
        const char* debtSql = "SELECT id,debtor_name,description,created_at,original_amount_dzd,notes FROM independent_debts WHERE id=?";
        const char* paySql = "SELECT receipt_number,paid_at,amount_dzd,payment_method,notes FROM independent_debt_payments WHERE debt_id=? ORDER BY paid_at,id";
        for (int row = 0; row < independentDebtsTable_->rowCount(); ++row) {
            if (independentDebtsTable_->isRowHidden(row)) continue;
            if (selectedOnly && !independentDebtsTable_->selectionModel()->isRowSelected(row, QModelIndex())) continue;
            const auto id = independentDebtsTable_->item(row, 0)->data(Qt::UserRole).toLongLong();
            if (sqlite3_prepare_v2(database_.handle(), debtSql, -1, &debt, nullptr) != SQLITE_OK) break;
            sqlite3_bind_int64(debt, 1, id);
            if (sqlite3_step(debt) != SQLITE_ROW) { sqlite3_finalize(debt); debt=nullptr; continue; }
            const auto field = [debt](int col) {
                const auto* v=sqlite3_column_text(debt,col);
                return QString::fromUtf8(v ? reinterpret_cast<const char*>(v) : "").toHtmlEscaped();
            };
            const auto original = sqlite3_column_int64(debt,4);
            const auto debtorName=field(1), detail=field(2), created=field(3), notes=field(5);
            rowsHtml += QStringLiteral("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td><td>%5</td></tr>")
                .arg(debtorName,detail,created,QString::number(original),notes);
            sqlite3_finalize(debt); debt=nullptr;
            sqlite3_prepare_v2(database_.handle(), "SELECT COALESCE(SUM(amount_dzd),0) FROM independent_debt_payments WHERE debt_id=?", -1, &payment, nullptr);
            sqlite3_bind_int64(payment,1,id); sqlite3_step(payment);
            const auto paid=sqlite3_column_int64(payment,0); sqlite3_finalize(payment); payment=nullptr;
            originalTotal += original; paidTotal += paid; remainingTotal += qMax<qlonglong>(0,original-paid);
            rowsHtml += QStringLiteral("<tr><td colspan='5'><b>دفعات الدين:</b></td></tr>");
            sqlite3_prepare_v2(database_.handle(), paySql, -1, &payment, nullptr);
            sqlite3_bind_int64(payment,1,id);
            while(sqlite3_step(payment)==SQLITE_ROW) {
                const auto pfield=[payment](int col) {
                    const auto* v=sqlite3_column_text(payment,col);
                    return QString::fromUtf8(v ? reinterpret_cast<const char*>(v) : "").toHtmlEscaped();
                };
                rowsHtml += QStringLiteral("<tr><td>%1</td><td>%2</td><td>%3 دج</td><td>%4</td><td>%5</td></tr>")
                    .arg(pfield(0),pfield(1),QString::number(sqlite3_column_int64(payment,2)),pfield(3),pfield(4));
            }
            sqlite3_finalize(payment); payment=nullptr;
        }
        const QString html = QStringLiteral(
            "<html><head><meta charset='utf-8'><style>body{font-family:Arial,Tahoma;direction:rtl;color:#243247}"
            "table{width:100%;border-collapse:collapse}td,th{border:1px solid #cbd5df;padding:7px;text-align:right}"
            "th{background:#eaf0f6}</style></head><body>%1<h2 align='center'>كشف الديون المستقلة %2</h2>"
            "<p>عدد الديون: %3 | أصل الديون: %4 دج | المسدد: %5 دج | المتبقي: %6 دج</p>"
            "<table><tr><th>المدين / رقم الوصل</th><th>البيان / التاريخ</th><th>المبلغ</th><th>الطريقة</th><th>ملاحظات</th></tr>%7</table></body></html>")
            .arg(agencyHeaderHtml(), selectedOnly ? QStringLiteral("— المحددة") : QString(),
                 QString::number(selectedOnly ? selected.size() : independentDebtsTable_->rowCount()),
                 QString::number(originalTotal),QString::number(paidTotal),QString::number(remainingTotal),rowsHtml);
        if (rowsHtml.isEmpty()) {
            QMessageBox::information(this, QStringLiteral("لا توجد ديون"), QStringLiteral("لا توجد ديون مطابقة للطباعة."));
            return;
        }
        printHtml(QStringLiteral("كشف الديون المستقلة"), html);
    }

    void openPaymentHistory() {
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("سجل الدفعات وتصحيحها"));
        dialog.setLayoutDirection(Qt::RightToLeft);
        dialog.resize(900, 520);
        auto* layout = new QVBoxLayout(&dialog);
        auto* historyFilter = new QLineEdit(&dialog);
        historyFilter->setPlaceholderText(QStringLiteral("ابحث باسم المستفيد أو رقم العقد..."));
        layout->addWidget(historyFilter);
        auto* table = makeTable({QStringLiteral("رقم العملية"), QStringLiteral("رقم الوصل"),
            QStringLiteral("التاريخ"), QStringLiteral("المستفيد"), QStringLiteral("العقد"),
            QStringLiteral("المبلغ"), QStringLiteral("الحالة")});
        layout->addWidget(table);
        auto* actions = new QHBoxLayout;
        auto* reverseButton = new QPushButton(QStringLiteral("عكس الدفعة المحددة"));
        auto* printReceiptButton = new QPushButton(QStringLiteral("طباعة الوصل"));
        auto* receiptButton = new QPushButton(QStringLiteral("تصدير الوصل PDF"));
        auto* closeButton = new QPushButton(QStringLiteral("إغلاق"));
        reverseButton->setEnabled(false);
        printReceiptButton->setEnabled(false);
        receiptButton->setEnabled(false);
        actions->addWidget(reverseButton);
        actions->addWidget(printReceiptButton);
        actions->addWidget(receiptButton);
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
            for (int row = 0; row < table->rowCount(); ++row) {
                const QString needle = historyFilter->text().trimmed();
                const bool matches = needle.isEmpty()
                    || table->item(row, 3)->text().contains(needle, Qt::CaseInsensitive)
                    || table->item(row, 4)->text().contains(needle, Qt::CaseInsensitive);
                table->setRowHidden(row, !matches);
            }
            reverseButton->setEnabled(false);
        };
        refresh();
        connect(historyFilter, &QLineEdit::textChanged, &dialog, [table](const QString& value) {
            for (int row = 0; row < table->rowCount(); ++row) {
                const bool matches = value.trimmed().isEmpty()
                    || table->item(row, 3)->text().contains(value.trimmed(), Qt::CaseInsensitive)
                    || table->item(row, 4)->text().contains(value.trimmed(), Qt::CaseInsensitive);
                table->setRowHidden(row, !matches);
            }
        });
        connect(table, &QTableWidget::itemSelectionChanged, &dialog, [table, reverseButton, printReceiptButton, receiptButton] {
            const int row = table->currentRow();
            reverseButton->setEnabled(row >= 0 && table->item(row, 6) &&
                table->item(row, 6)->data(Qt::UserRole).toString() == QStringLiteral("posted"));
            printReceiptButton->setEnabled(row >= 0 && table->item(row, 0));
            receiptButton->setEnabled(row >= 0 && table->item(row, 0));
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
        connect(printReceiptButton, &QPushButton::clicked, &dialog, [&] {
            const int row = table->currentRow();
            if (row < 0 || !table->item(row, 0)) return;
            try { printReceipt(table->item(row, 0)->data(Qt::UserRole).toLongLong()); }
            catch (const std::exception& error) { QMessageBox::warning(&dialog, QStringLiteral("تعذرت طباعة الوصل"), QString::fromUtf8(error.what())); }
        });
        connect(receiptButton, &QPushButton::clicked, &dialog, [&] {
            const int row = table->currentRow();
            if (row < 0 || !table->item(row, 0)) return;
            try { exportReceiptPdf(table->item(row, 0)->data(Qt::UserRole).toLongLong()); }
            catch (const std::exception& error) { QMessageBox::warning(&dialog, QStringLiteral("تعذر تصدير الوصل"), QString::fromUtf8(error.what())); }
        });
        connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
        dialog.exec();
        refreshInstallments();
        refreshObligations(static_cast<taqsit::ObligationKind>(obligationKind_->currentData().toInt()));
        refreshDashboard();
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
            auto* defer = new QRadioButton(QStringLiteral("تسجيل النقص كدين مستقل جديد (يظهر في قائمة الديون المستقلة)"), group);
            auto* arrears = new QRadioButton(QStringLiteral("إبقاء النقص كمتأخرات من القسط الأصلي (يظهر في سجل المتأخرات)"), group);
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
            // A partial payment may create a deferred debt or arrears entry.
            // Refresh the currently selected obligation view immediately.
            refreshObligations(static_cast<taqsit::ObligationKind>(obligationKind_->currentData().toInt()));
            refreshDashboard();
            QMessageBox::information(this, QStringLiteral("تم التحصيل"),
                QStringLiteral("تم تسجيل الدفعة. رقم العملية: %1").arg(static_cast<qlonglong>(result.paymentId)));
        } catch (const std::exception& error) {
            showError(QStringLiteral("تعذر تسجيل الدفعة"), error);
        }
    }


    void refreshDashboard() {
        try {
            const auto active = database_.scalarInt("SELECT COUNT(*) FROM beneficiaries WHERE status='active';");
            const auto sales = database_.scalarInt("SELECT COALESCE(SUM(total_price_dzd),0) FROM contracts WHERE status<>'cancelled';");
            const auto downPayments = database_.scalarInt("SELECT COALESCE(SUM(down_payment_dzd),0) FROM contracts WHERE status<>'cancelled';");
            const auto collectedPayments = database_.scalarInt("SELECT COALESCE(SUM(amount_dzd),0) FROM payments WHERE status='posted';");
            const auto additionalPayments = database_.scalarInt("SELECT COALESCE(SUM(amount_dzd),0) FROM additional_payments WHERE status='posted';");
            const auto collected = downPayments + collectedPayments + additionalPayments;
            const auto outstanding = std::max<std::int64_t>(0, sales - collected);
            dashboardLabel_->setText(
                QStringLiteral("المستفيدون النشطون: %1     |     إجمالي المبيعات: %2 دج     |     المحصل: %3 دج     |     المتبقي: %4 دج")
                    .arg(static_cast<qlonglong>(active))
                    .arg(static_cast<qlonglong>(sales))
                    .arg(static_cast<qlonglong>(collected))
                    .arg(static_cast<qlonglong>(outstanding)));
        } catch (const std::exception& error) {
            dashboardLabel_->setText(QStringLiteral("تعذر تحميل ملخص الحسابات: ") + QString::fromUtf8(error.what()));
        }
    }

    void savePdf(const QString& title, const QString& html) {
        const auto path = QFileDialog::getSaveFileName(this, title,
            QDir::homePath() + QStringLiteral("/taqsit-report.pdf"), QStringLiteral("ملف PDF (*.pdf)"));
        if (path.isEmpty()) return;
        auto outputPath = path;
        if (!outputPath.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive)) outputPath += QStringLiteral(".pdf");
        QPrinter printer(QPrinter::HighResolution);
        printer.setOutputFormat(QPrinter::PdfFormat);
        printer.setOutputFileName(outputPath);
        printer.setPageSize(QPageSize(QPageSize::A4));
        printer.setPageMargins(QMarginsF(15, 16, 15, 16), QPageLayout::Millimeter);
        QTextDocument document;
        document.setDefaultFont(QFont(QStringLiteral("Arial"), 10));
        document.setPageSize(QPageSize(QPageSize::A4).size(QPageSize::Point));
        document.setDocumentMargin(12);
        document.setHtml(html);
        document.print(&printer);
        if (printer.printerState() == QPrinter::Error) {
            QMessageBox::critical(this, QStringLiteral("فشل التصدير"), QStringLiteral("تعذر إنشاء ملف PDF."));
            return;
        }
        QMessageBox::information(this, QStringLiteral("تم التصدير"), QStringLiteral("تم حفظ الملف في:\\n") + outputPath);
    }

    void printHtml(const QString& title, const QString& html) {
        // Diagnostics: appended to %TEMP%\taqsit-print.log on every print attempt.
        const auto log = [](const QString& line) {
            QFile file(QDir::temp().filePath(QStringLiteral("taqsit-print.log")));
            if (!file.open(QIODevice::Append | QIODevice::Text)) return;
            QTextStream out(&file);
            out.setCodec("UTF-8");
            out << QDateTime::currentDateTime().toString(Qt::ISODateWithMs) << "  " << line << "\n";
        };

        // Build and show our own preview before querying Windows for printers.
        // This keeps preview usable even when Qt cannot enumerate the Windows spooler.
        log(QStringLiteral("==== printHtml '%1' qt=%2 html.size=%3").arg(title, QString::fromLatin1(qVersion())).arg(html.size()));
        QTextDocument document;
        document.setDefaultFont(QFont(QStringLiteral("Arial"), 10));
        document.setPageSize(QPageSize(QPageSize::A4).size(QPageSize::Point));
        document.setDocumentMargin(12);
        document.setHtml(html);
        log(QStringLiteral("document pageCount=%1 size=%2x%3 empty=%4")
                .arg(document.pageCount()).arg(document.size().width()).arg(document.size().height()).arg(document.isEmpty()));

        // Own preview: render the pages to images ourselves. This never touches a
        // printer driver, so the preview cannot be blank because of a printer problem.
        const QSizeF pageSize = document.pageSize();
        const int pageCount = qMax(1, document.pageCount());
        const qreal scale = 1.4;
        QList<QPixmap> pages;
        for (int i = 0; i < pageCount; ++i) {
            QImage image(int(pageSize.width() * scale) + 1, int(pageSize.height() * scale) + 1, QImage::Format_ARGB32);
            image.fill(Qt::white);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::TextAntialiasing);
            painter.scale(scale, scale);
            const QRectF clip(0, i * pageSize.height(), pageSize.width(), pageSize.height());
            painter.translate(0, -clip.top());
            painter.setClipRect(clip);
            document.drawContents(&painter, clip);
            painter.end();
            pages.append(QPixmap::fromImage(image));
        }
        log(QStringLiteral("preview rendered %1 page(s), page=%2x%3").arg(pages.size()).arg(pageSize.width()).arg(pageSize.height()));

        bool printRequested = false;
        {
            QDialog previewDialog(this);
            previewDialog.setWindowTitle(title + QStringLiteral(" — معاينة قبل الطباعة"));
            previewDialog.setLayoutDirection(Qt::RightToLeft);
            previewDialog.resize(920, 780);
            auto* layout = new QVBoxLayout(&previewDialog);
            auto* scroll = new QScrollArea(&previewDialog);
            scroll->setWidgetResizable(true);
            scroll->setBackgroundRole(QPalette::Dark);
            auto* content = new QWidget;
            auto* pagesLayout = new QVBoxLayout(content);
            pagesLayout->setSpacing(14);
            for (const QPixmap& pixmap : pages) {
                auto* label = new QLabel(content);
                label->setPixmap(pixmap);
                pagesLayout->addWidget(label, 0, Qt::AlignHCenter);
            }
            scroll->setWidget(content);
            layout->addWidget(scroll, 1);

            auto* actions = new QHBoxLayout();
            auto* printButton = new QPushButton(QStringLiteral("طباعة"), &previewDialog);
            auto* closeButton = new QPushButton(QStringLiteral("إغلاق"), &previewDialog);
            printButton->setDefault(true);
            actions->addStretch();
            actions->addWidget(printButton);
            actions->addWidget(closeButton);
            layout->addLayout(actions);
            connect(printButton, &QPushButton::clicked, &previewDialog, [&] {
                printRequested = true;
                previewDialog.accept();
            });
            connect(closeButton, &QPushButton::clicked, &previewDialog, &QDialog::reject);
            previewDialog.exec();
        }

        if (!printRequested) return;

        const QList<QPrinterInfo> printers = QPrinterInfo::availablePrinters();
        const QPrinterInfo defaultInfo = QPrinterInfo::defaultPrinter();
        log(QStringLiteral("availablePrinters=%1 default='%2' platform=%3")
                .arg(printers.size()).arg(defaultInfo.printerName(), QGuiApplication::platformName()));
        for (const auto& info : printers)
            log(QStringLiteral("  printer '%1' null=%2 default=%3 state=%4")
                    .arg(info.printerName()).arg(info.isNull()).arg(info.isDefault()).arg(static_cast<int>(info.state())));

        if (printers.isEmpty()) {
            log(QStringLiteral("No printers enumerated by Qt; preview was shown successfully."));
            const auto answer = QMessageBox::question(this, QStringLiteral("لا توجد طابعة متاحة"),
                QStringLiteral("تم عرض المعاينة بنجاح، لكن Windows لم يوفّر قائمة طابعات إلى Qt. "
                               "يمكنك حفظ المستند الآن بصيغة PDF ثم طباعته لاحقاً. هل تريد تصدير PDF؟"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
            if (answer == QMessageBox::Yes) savePdf(title, html);
            return;
        }

        QPrinterInfo selectedPrinter = defaultInfo;
        if (selectedPrinter.isNull()) selectedPrinter = printers.first();

        QPrinter printer(selectedPrinter, QPrinter::HighResolution);
        if (!printer.isValid()) {
            log(QStringLiteral("Selected printer '%1' is invalid.").arg(selectedPrinter.printerName()));
            const auto answer = QMessageBox::question(this, QStringLiteral("تعذر تهيئة الطابعة"),
                QStringLiteral("ظهرت الطابعة «%1» في القائمة لكن تعذر تهيئتها. هل تريد حفظ المستند بصيغة PDF؟")
                    .arg(selectedPrinter.printerName().toHtmlEscaped()),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
            if (answer == QMessageBox::Yes) savePdf(title, html);
            return;
        }
        printer.setPageSize(QPageSize(QPageSize::A4));
        printer.setPageMargins(QMarginsF(15, 16, 15, 16), QPageLayout::Millimeter);
        log(QStringLiteral("selected='%1' valid=%2 res=%3 pageRect=%4x%5 outputFormat=%6")
                .arg(selectedPrinter.printerName()).arg(printer.isValid()).arg(printer.resolution())
                .arg(printer.pageRect().width()).arg(printer.pageRect().height()).arg(static_cast<int>(printer.outputFormat())));

        printer.setDocName(title);
        QPrintDialog printDialog(&printer, this);
        printDialog.setWindowTitle(QStringLiteral("إعدادات الطباعة"));
        const int dialogResult = printDialog.exec();
        log(QStringLiteral("QPrintDialog result=%1 printer='%2'").arg(dialogResult).arg(printer.printerName()));
        if (dialogResult != QDialog::Accepted) return;

        document.print(&printer);
        log(QStringLiteral("print done state=%1 printer='%2'").arg(static_cast<int>(printer.printerState())).arg(printer.printerName()));
        if (printer.printerState() == QPrinter::Error) {
            const auto answer = QMessageBox::question(this, QStringLiteral("فشلت الطباعة"),
                QStringLiteral("رفض Windows بدء الطباعة على الطابعة «%1». هل تريد فتح المستند كملف PDF لطباعته من برنامج عرض PDF؟")
                    .arg(printer.printerName().toHtmlEscaped()));
            if (answer == QMessageBox::Yes) {
                const QString pdfPath = QDir::temp().filePath(QStringLiteral("taqsit-print-%1.pdf")
                    .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))));
                QPrinter pdfPrinter(QPrinter::HighResolution);
                pdfPrinter.setOutputFormat(QPrinter::PdfFormat);
                pdfPrinter.setOutputFileName(pdfPath);
                pdfPrinter.setPageSize(QPageSize(QPageSize::A4));
                pdfPrinter.setPageMargins(QMarginsF(15, 16, 15, 16), QPageLayout::Millimeter);
                document.print(&pdfPrinter);
                QDesktopServices::openUrl(QUrl::fromLocalFile(pdfPath));
            }
        }
    }

    void openReports() {
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("التقارير والتحصيل"));
        dialog.setLayoutDirection(Qt::RightToLeft);
        dialog.resize(980, 600);
        auto* root = new QVBoxLayout(&dialog);
        auto* filters = new QHBoxLayout;
        auto* from = new QDateEdit(QDate::currentDate().addYears(-1), &dialog);
        auto* to = new QDateEdit(QDate::currentDate(), &dialog);
        from->setCalendarPopup(true); to->setCalendarPopup(true);
        from->setDisplayFormat(QStringLiteral("yyyy-MM-dd")); to->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
        auto* status = new QComboBox(&dialog);
        auto* beneficiarySearch = new QLineEdit(&dialog);
        beneficiarySearch->setPlaceholderText(QStringLiteral("اسم المستفيد"));
        auto* contractSearch = new QLineEdit(&dialog);
        contractSearch->setPlaceholderText(QStringLiteral("رقم العقد"));
        status->addItem(QStringLiteral("كل الحركات"), QStringLiteral("all"));
        status->addItem(QStringLiteral("الدفعات المسجلة فقط"), QStringLiteral("posted"));
        status->addItem(QStringLiteral("الحركات المعكوسة فقط"), QStringLiteral("reversed"));
        filters->addWidget(new QLabel(QStringLiteral("من:")));
        filters->addWidget(from);
        filters->addWidget(new QLabel(QStringLiteral("إلى:")));
        filters->addWidget(to);
        filters->addWidget(status);
        filters->addWidget(beneficiarySearch);
        filters->addWidget(contractSearch);
        auto* refresh = new QPushButton(QStringLiteral("عرض التقرير"), &dialog);
        filters->addWidget(refresh);
        root->addLayout(filters);
        auto* summary = new QLabel(&dialog);
        summary->setWordWrap(true);
        summary->setStyleSheet(QStringLiteral("background:#e8f1f8; color:#173b59; border:1px solid #d2e1ee; border-radius:8px; padding:12px; font-weight:700;"));
        root->addWidget(summary);
        auto* table = new QTableWidget(&dialog);
        table->setColumnCount(6);
        table->setHorizontalHeaderLabels({QStringLiteral("رقم الوصل"), QStringLiteral("التاريخ"),
            QStringLiteral("المستفيد"), QStringLiteral("العقد"), QStringLiteral("المبلغ"), QStringLiteral("الحالة")});
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::ExtendedSelection);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table->verticalHeader()->setVisible(false);
        table->setMinimumHeight(320);
        root->addWidget(table, 1);
        auto* actions = new QHBoxLayout;
        auto* print = new QPushButton(QStringLiteral("طباعة التقرير كاملاً"), &dialog);
        auto* printSelected = new QPushButton(QStringLiteral("طباعة الصفوف المحددة"), &dialog);
        auto* pdf = new QPushButton(QStringLiteral("تصدير التقرير كاملاً PDF"), &dialog);
        auto* pdfSelected = new QPushButton(QStringLiteral("تصدير المحدد PDF"), &dialog);
        auto* close = new QPushButton(QStringLiteral("إغلاق"), &dialog);
        print->setIcon(style()->standardIcon(QStyle::SP_DialogApplyButton));
        printSelected->setIcon(style()->standardIcon(QStyle::SP_DialogApplyButton));
        pdf->setIcon(style()->standardIcon(QStyle::SP_DialogSaveButton));
        pdfSelected->setIcon(style()->standardIcon(QStyle::SP_DialogSaveButton));
        printSelected->setEnabled(false);
        pdfSelected->setEnabled(false);
        actions->addWidget(print); actions->addWidget(printSelected);
        actions->addWidget(pdf); actions->addWidget(pdfSelected);
        actions->addStretch(); actions->addWidget(close);
        root->addLayout(actions);

        QString reportHtml;
        const auto load = [&] {
            if (from->date() > to->date()) {
                QMessageBox::warning(&dialog, QStringLiteral("فترة غير صحيحة"), QStringLiteral("تاريخ البداية يجب ألا يتجاوز تاريخ النهاية."));
                return;
            }
            const auto statusValue = status->currentData().toString().toStdString();
            sqlite3_stmt* query = nullptr;
            const char* sql =
                "SELECT receipt_number,paid_at,full_name,contract_number,amount_dzd,status FROM ("
                "SELECT p.receipt_number AS receipt_number,p.paid_at AS paid_at,b.full_name AS full_name,c.contract_number AS contract_number,p.amount_dzd AS amount_dzd,p.status AS status,p.id AS sort_id "
                "FROM payments p JOIN contracts c ON c.id=p.contract_id JOIN beneficiaries b ON b.id=c.beneficiary_id "
                "UNION ALL "
                "SELECT 'إضافي-'||a.receipt_number,a.paid_at,b.full_name,c.contract_number,a.amount_dzd,a.status,a.id+1000000000 "
                "FROM additional_payments a JOIN contracts c ON c.id=a.contract_id JOIN beneficiaries b ON b.id=c.beneficiary_id) "
                "WHERE date(paid_at)>=date(?) AND date(paid_at)<=date(?) AND (?='all' OR status=?) "
                "AND (?='' OR instr(lower(full_name),lower(?))>0) "
                "AND (?='' OR instr(lower(contract_number),lower(?))>0) ORDER BY paid_at,sort_id";
            if (sqlite3_prepare_v2(database_.handle(), sql, -1, &query, nullptr) != SQLITE_OK)
                throw std::runtime_error(sqlite3_errmsg(database_.handle()));
            const auto fromText = from->date().toString(Qt::ISODate).toStdString();
            const auto toText = to->date().toString(Qt::ISODate).toStdString();
            sqlite3_bind_text(query, 1, fromText.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(query, 2, toText.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(query, 3, statusValue.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(query, 4, statusValue.c_str(), -1, SQLITE_TRANSIENT);
            const auto beneficiaryNeedle = beneficiarySearch->text().trimmed().toUtf8();
            const auto contractNeedle = contractSearch->text().trimmed().toUtf8();
            sqlite3_bind_text(query, 5, beneficiaryNeedle.constData(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(query, 6, beneficiaryNeedle.constData(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(query, 7, contractNeedle.constData(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(query, 8, contractNeedle.constData(), -1, SQLITE_TRANSIENT);
            table->setRowCount(0);
            qint64 postedTotal = 0, reversedTotal = 0;
            int row = 0;
            QString rowsHtml;
            int stepResult = SQLITE_OK;
            while ((stepResult = sqlite3_step(query)) == SQLITE_ROW) {
                const auto textAt = [query](int col) {
                    const auto* value = sqlite3_column_text(query, col);
                    return QString::fromUtf8(value ? reinterpret_cast<const char*>(value) : "");
                };
                const auto amount = sqlite3_column_int64(query, 4);
                const auto state = textAt(5);
                if (state == QStringLiteral("posted")) postedTotal += amount; else reversedTotal += amount;
                const int current = row++;
                table->insertRow(current);
                const QStringList cells{textAt(0), textAt(1), textAt(2), textAt(3),
                    QString::number(static_cast<qlonglong>(amount)) + QStringLiteral(" دج"), statusText(state.toStdString())};
                for (int col=0; col<cells.size(); ++col) {
                    auto* cell = new QTableWidgetItem(cells[col]);
                    if (col == 4) cell->setTextAlignment(Qt::AlignCenter);
                    table->setItem(current,col,cell);
                }
                rowsHtml += QStringLiteral("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td><td class='amount'>%5</td><td>%6</td></tr>")
                    .arg(cells[0].toHtmlEscaped(),cells[1].toHtmlEscaped(),cells[2].toHtmlEscaped(),
                         cells[3].toHtmlEscaped(),cells[4].toHtmlEscaped(),cells[5].toHtmlEscaped());
            }
            sqlite3_finalize(query);
            if (stepResult != SQLITE_DONE)
                throw std::runtime_error(sqlite3_errmsg(database_.handle()));

            const auto period = from->date().toString("dd/MM/yyyy") + QStringLiteral(" — ") + to->date().toString("dd/MM/yyyy");
            const QString emptyRow = row == 0
                ? QStringLiteral("<tr><td colspan='6' class='empty'>لا توجد حركات ضمن الفترة المحددة.</td></tr>") : QString();
            reportHtml = QStringLiteral(
                "<html><head><meta charset='utf-8'><style>"
                "body{font-family:Arial,'Tahoma',sans-serif;direction:rtl;color:#243247;font-size:10pt;}"
                ".masthead{border-bottom:3px solid #315875;padding:0 0 14px 0;margin-bottom:18px;}"
                ".brand{font-size:11pt;color:#54718a;font-weight:bold;}"
                "h1{font-size:21pt;color:#173b59;margin:5px 0 3px 0;}"
                ".subtitle{color:#718096;font-size:9pt;}"
                ".meta{background:#f1f5f9;border:1px solid #dce5ee;padding:10px 13px;margin:14px 0;}"
                ".cards{width:100%;border-collapse:separate;border-spacing:8px 0;margin:14px 0 18px 0;}"
                ".cards td{background:#edf4f9;border:1px solid #dce7f0;padding:11px;width:33%;}"
                ".metric-label{color:#61768a;font-size:8pt;}.metric{font-size:14pt;font-weight:bold;color:#173b59;margin-top:4px;}"
                "table.data{width:100%;border-collapse:collapse;margin-top:12px;}"
                "table.data th{background:#315875;color:#fff;padding:9px 7px;border:1px solid #315875;text-align:right;}"
                "table.data td{padding:8px 7px;border:1px solid #dce5ee;}"
                "table.data tr:nth-child(even){background:#f5f8fb;}.amount{font-weight:bold;white-space:nowrap;}"
                ".empty{text-align:center;color:#718096;padding:22px!important;}"
                ".footer{border-top:1px solid #dce5ee;margin-top:22px;padding-top:10px;color:#718096;font-size:8pt;}"
                "</style></head><body dir='rtl'>"
                "%9<h1>تقرير حركة التحصيل</h1><div class='subtitle'>كشف تفصيلي بالدفعات المسجلة والحركات المعكوسة</div>"
                "<div class='meta'><b>الفترة:</b> %1 &nbsp;&nbsp; <b>نوع الحركات:</b> %2"
                " &nbsp;&nbsp; <b>تاريخ إعداد التقرير:</b> %3</div>"
                "<table class='cards'><tr>"
                "<td><div class='metric-label'>عدد الحركات</div><div class='metric'>%4</div></td>"
                "<td><div class='metric-label'>الدفعات المسجلة</div><div class='metric'>%5 دج</div></td>"
                "<td><div class='metric-label'>الحركات المعكوسة</div><div class='metric'>%6 دج</div></td>"
                "</tr></table>"
                "<table class='data'><thead><tr><th>رقم الوصل</th><th>التاريخ</th><th>المستفيد</th>"
                "<th>العقد</th><th>المبلغ</th><th>الحالة</th></tr></thead><tbody>%7%8</tbody></table>"
                "<div class='footer'>هذا التقرير مستخرج من السجل المحلي لتطبيق تقسيط. "
                "المبالغ بالدينار الجزائري (دج). &nbsp; | &nbsp; تطوير: Reda Halloub — titouhalloub@gmail.com</div></body></html>")
                .arg(period.toHtmlEscaped(),
                     status->currentText().toHtmlEscaped(),
                     QDate::currentDate().toString("dd/MM/yyyy"),
                     QString::number(row),
                     QString::number(static_cast<qlonglong>(postedTotal)),
                     QString::number(static_cast<qlonglong>(reversedTotal)),
                     rowsHtml, emptyRow).arg(agencyHeaderHtml());
            summary->setText(QStringLiteral("عدد الحركات: %1   |   الدفعات المسجلة: %2 دج   |   الحركات المعكوسة: %3 دج")
                .arg(row).arg(static_cast<qlonglong>(postedTotal)).arg(static_cast<qlonglong>(reversedTotal)));
        };
        connect(refresh, &QPushButton::clicked, &dialog, [&] {
            try { load(); } catch (const std::exception& error) {
                QMessageBox::critical(&dialog, QStringLiteral("تعذر إنشاء التقرير"), QString::fromUtf8(error.what()));
            }
        });
        connect(status, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&] {
            try { load(); } catch (const std::exception& error) {
                QMessageBox::critical(&dialog, QStringLiteral("تعذر تحديث التقرير"), QString::fromUtf8(error.what()));
            }
        });
        connect(beneficiarySearch, &QLineEdit::textChanged, &dialog, [&] {
            try { load(); } catch (const std::exception& error) {
                QMessageBox::critical(&dialog, QStringLiteral("تعذر تحديث التقرير"), QString::fromUtf8(error.what()));
            }
        });
        connect(contractSearch, &QLineEdit::textChanged, &dialog, [&] {
            try { load(); } catch (const std::exception& error) {
                QMessageBox::critical(&dialog, QStringLiteral("تعذر تحديث التقرير"), QString::fromUtf8(error.what()));
            }
        });
        connect(from, &QDateEdit::dateChanged, &dialog, [&] {
            if (from->date() <= to->date()) {
                try { load(); } catch (const std::exception& error) {
                    QMessageBox::critical(&dialog, QStringLiteral("تعذر تحديث التقرير"), QString::fromUtf8(error.what()));
                }
            }
        });
        connect(to, &QDateEdit::dateChanged, &dialog, [&] {
            if (from->date() <= to->date()) {
                try { load(); } catch (const std::exception& error) {
                    QMessageBox::critical(&dialog, QStringLiteral("تعذر تحديث التقرير"), QString::fromUtf8(error.what()));
                }
            }
        });
        connect(table, &QTableWidget::itemSelectionChanged, &dialog, [table, printSelected, pdfSelected] {
            const bool hasSelection = !table->selectionModel()->selectedRows().isEmpty();
            printSelected->setEnabled(hasSelection);
            pdfSelected->setEnabled(hasSelection);
        });
        connect(print, &QPushButton::clicked, &dialog, [&] {
            if (reportHtml.isEmpty()) load();
            if (!reportHtml.isEmpty()) printHtml(QStringLiteral("طباعة تقرير التحصيل"), reportHtml);
        });
        const auto selectedReportHtml = [&]() -> QString {
            const auto selected = table->selectionModel()->selectedRows();
            if (selected.isEmpty()) return {};
            QString selectedRowsHtml;
            for (const auto& index : selected) {
                const int row = index.row();
                selectedRowsHtml += QStringLiteral("<tr>");
                for (int col = 0; col < table->columnCount(); ++col) {
                    const auto* cell = table->item(row, col);
                    selectedRowsHtml += QStringLiteral("<td>%1</td>").arg(cell ? cell->text().toHtmlEscaped() : QString());
                }
                selectedRowsHtml += QStringLiteral("</tr>");
            }
            QString selectedHtml = reportHtml;
            const int bodyStart = selectedHtml.indexOf(QStringLiteral("<tbody>"));
            const int bodyEnd = selectedHtml.indexOf(QStringLiteral("</tbody>"), bodyStart);
            if (bodyStart < 0 || bodyEnd <= bodyStart) return {};
            selectedHtml.replace(bodyStart, bodyEnd + 8 - bodyStart,
                QStringLiteral("<tbody>") + selectedRowsHtml + QStringLiteral("</tbody>"));
            selectedHtml.replace(QStringLiteral("<div class='meta'>"),
                QStringLiteral("<div class='meta'>عدد الحركات المحددة: %1 &nbsp; | &nbsp; ").arg(selected.size()));
            selectedHtml.replace(QStringLiteral("تقرير حركة التحصيل"),
                QStringLiteral("تقرير حركة التحصيل — المحدد"));
            return selectedHtml;
        };
        connect(printSelected, &QPushButton::clicked, &dialog, [&] {
            if (reportHtml.isEmpty()) load();
            if (reportHtml.isEmpty()) return;
            const auto html = selectedReportHtml();
            if (html.isEmpty()) {
                QMessageBox::warning(&dialog, QStringLiteral("لا توجد صفوف محددة"),
                    QStringLiteral("حدد صفاً واحداً أو أكثر بالماوس أولاً."));
                return;
            }
            printHtml(QStringLiteral("طباعة الصفوف المحددة"), html);
        });
        connect(pdf, &QPushButton::clicked, &dialog, [&] {
            if (reportHtml.isEmpty()) load();
            if (!reportHtml.isEmpty()) savePdf(QStringLiteral("تصدير التقرير كاملاً"), reportHtml);
        });
        connect(pdfSelected, &QPushButton::clicked, &dialog, [&] {
            if (reportHtml.isEmpty()) load();
            if (reportHtml.isEmpty()) return;
            const auto html = selectedReportHtml();
            if (html.isEmpty()) {
                QMessageBox::warning(&dialog, QStringLiteral("لا توجد صفوف محددة"),
                    QStringLiteral("حدد صفاً واحداً أو أكثر بالماوس أولاً."));
                return;
            }
            savePdf(QStringLiteral("تصدير الصفوف المحددة PDF"), html);
        });
        connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
        load();
        dialog.exec();
    }

    QString receiptHtml(std::int64_t paymentId) {
        taqsit::PaymentService payments(database_);
        const auto rows = payments.listPayments();
        const auto found = std::find_if(rows.begin(), rows.end(),
            [paymentId](const taqsit::PaymentListItem& item) { return item.id == paymentId; });
        if (found == rows.end()) throw std::runtime_error("Payment record not found");
        return QStringLiteral(
            "<html><head><meta charset='utf-8'><style>body{font-family:Arial,'Tahoma',sans-serif;direction:rtl;color:#243247}"
            "p{font-size:11pt}h2{color:#173b59}h3{color:#173b59;border:1px solid #dce5ee;padding:12px;background:#f4f7fb}</style></head>"
            "<body dir='rtl'>%1<h2 align='center'>وصل استلام</h2>"
            "<p>رقم الوصل: %2</p><p>التاريخ: %3</p><p>المستفيد: %4</p>"
            "<p>رقم العقد: %5</p><h3>المبلغ المستلم: %6 دج</h3>"
            "<p>الحالة: %7</p><hr/><p>إمضاء المستلم: __________________</p></body></html>")
            .arg(agencyHeaderHtml(),
                 QString::fromStdString(found->receiptNumber).toHtmlEscaped(),
                 QString::fromStdString(found->paidAt).toHtmlEscaped(),
                 QString::fromStdString(found->beneficiaryName).toHtmlEscaped(),
                 QString::fromStdString(found->contractNumber).toHtmlEscaped(),
                 QString::number(static_cast<qlonglong>(found->amount.dinars())),
                 statusText(found->status).toHtmlEscaped());
    }

    void printReceipt(std::int64_t paymentId) {
        printHtml(QStringLiteral("طباعة وصل الدفع"), receiptHtml(paymentId));
    }

    void exportReceiptPdf(std::int64_t paymentId) {
        savePdf(QStringLiteral("تصدير وصل الدفع"), receiptHtml(paymentId));
    }

    void manageBackup() {
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("النسخ الاحتياطي ونقل البيانات"));
        dialog.setLayoutDirection(Qt::RightToLeft);
        auto* layout = new QVBoxLayout(&dialog);
        layout->addWidget(new QLabel(QStringLiteral(
            "يمكنك حفظ قاعدة البيانات كاملة في ملف .taqsit ونقل الملف يدوياً إلى جهاز آخر. "
            "الملف يحتوي المستفيدين والعقود والدفعات وسجل التدقيق."), &dialog));
        auto* backup = new QPushButton(QStringLiteral("إنشاء نسخة احتياطية / تصدير"), &dialog);
        auto* restore = new QPushButton(QStringLiteral("استعادة / استيراد نسخة"), &dialog);
        auto* close = new QPushButton(QStringLiteral("إغلاق"), &dialog);
        layout->addWidget(backup); layout->addWidget(restore); layout->addWidget(close);
        connect(backup, &QPushButton::clicked, &dialog, [this] {
            const auto path = QFileDialog::getSaveFileName(this, QStringLiteral("حفظ نسخة تقسيط"),
                QDir::homePath() + QStringLiteral("/taqsit-backup.taqsit"),
                QStringLiteral("نسخة تقسيط (*.taqsit);;SQLite (*.sqlite)"));
            if (path.isEmpty()) return;
            try {
                database_.backupTo(path.toStdString());
                QMessageBox::information(this, QStringLiteral("اكتمل النسخ"), QStringLiteral("تم إنشاء نسخة سليمة قابلة للنقل."));
            } catch (const std::exception& error) { showError(QStringLiteral("فشل النسخ الاحتياطي"), error); }
        });
        connect(restore, &QPushButton::clicked, &dialog, [this] {
            const auto path = QFileDialog::getOpenFileName(this, QStringLiteral("اختيار نسخة تقسيط"),
                QDir::homePath(), QStringLiteral("نسخة تقسيط (*.taqsit *.sqlite);;كل الملفات (*)"));
            if (path.isEmpty()) return;
            if (QMessageBox::question(this, QStringLiteral("تأكيد الاستعادة"),
                QStringLiteral("سيتم استبدال البيانات الحالية بمحتوى النسخة المختارة. سيتم الاحتفاظ بنسخة أمان تلقائية أثناء العملية. هل تريد المتابعة؟"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
            try {
                database_.restoreFrom(path.toStdString());
                refreshBeneficiaries();
                refreshObligations(static_cast<taqsit::ObligationKind>(obligationKind_->currentData().toInt()));
                refreshIndependentDebts();
                refreshDashboard();
                QMessageBox::information(this, QStringLiteral("اكتملت الاستعادة"), QStringLiteral("تم التحقق من النسخة واستعادة البيانات."));
            } catch (const std::exception& error) { showError(QStringLiteral("فشلت الاستعادة"), error); }
        });
        connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
        dialog.exec();
    }

    QString settingValue(const QString& key) const {
        sqlite3_stmt* query = nullptr;
        if (sqlite3_prepare_v2(database_.handle(), "SELECT value FROM settings WHERE key=?;", -1, &query, nullptr) != SQLITE_OK)
            throw std::runtime_error(sqlite3_errmsg(database_.handle()));
        const QByteArray encodedKey = key.toUtf8();
        sqlite3_bind_text(query, 1, encodedKey.constData(), -1, SQLITE_TRANSIENT);
        QString value;
        if (sqlite3_step(query) == SQLITE_ROW) {
            const auto* raw = sqlite3_column_text(query, 0);
            value = QString::fromUtf8(raw ? reinterpret_cast<const char*>(raw) : "");
        }
        sqlite3_finalize(query);
        return value;
    }

    void saveSetting(const QString& key, const QString& value) {
        sqlite3_stmt* statement = nullptr;
        const char* sql = "INSERT INTO settings(key,value,updated_at) VALUES(?,?,CURRENT_TIMESTAMP) "
                          "ON CONFLICT(key) DO UPDATE SET value=excluded.value,updated_at=CURRENT_TIMESTAMP;";
        if (sqlite3_prepare_v2(database_.handle(), sql, -1, &statement, nullptr) != SQLITE_OK)
            throw std::runtime_error(sqlite3_errmsg(database_.handle()));
        const QByteArray encodedKey = key.toUtf8();
        const QByteArray encodedValue = value.toUtf8();
        sqlite3_bind_text(statement, 1, encodedKey.constData(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(statement, 2, encodedValue.constData(), -1, SQLITE_TRANSIENT);
        const int result = sqlite3_step(statement);
        sqlite3_finalize(statement);
        if (result != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(database_.handle()));
    }

    QString agencyHeaderHtml() const {
        const auto field = [this](const QString& key) { return settingValue(QStringLiteral("agency_") + key).toHtmlEscaped(); };
        const QString name = field(QStringLiteral("name"));
        const QString owner = field(QStringLiteral("owner"));
        const QString registration = field(QStringLiteral("registration"));
        const QString address = field(QStringLiteral("address"));
        const QString phone = field(QStringLiteral("phone"));
        const QString email = field(QStringLiteral("email"));
        const QString storedLogo = settingValue(QStringLiteral("agency_logo_png_base64"));
        QString logo;
        if (!storedLogo.isEmpty()) {
            const QByteArray rawLogo = QByteArray::fromBase64(storedLogo.toLatin1());
            QImage sourceLogo;
            if (sourceLogo.loadFromData(rawLogo)) {
                // QTextDocument's HTML renderer does not consistently honor CSS max-width/
                // max-height. Normalize the actual embedded bitmap to the exact print slot.
                QImage printLogo(105, 75, QImage::Format_ARGB32);
                printLogo.fill(Qt::transparent);
                const QImage fitted = sourceLogo.scaled(
                    printLogo.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
                QPainter painter(&printLogo);
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
                painter.drawImage((printLogo.width() - fitted.width()) / 2,
                                  (printLogo.height() - fitted.height()) / 2, fitted);
                painter.end();
                QByteArray normalized;
                QBuffer buffer(&normalized);
                if (buffer.open(QIODevice::WriteOnly) && printLogo.save(&buffer, "PNG"))
                    logo = QString::fromLatin1(normalized.toBase64());
            }
        }
        QString contact;
        if (!registration.isEmpty()) contact += QStringLiteral("<span>السجل التجاري: %1</span> &nbsp; ").arg(registration);
        if (!address.isEmpty()) contact += QStringLiteral("<span>%1</span> &nbsp; ").arg(address);
        if (!phone.isEmpty()) contact += QStringLiteral("<span>الهاتف: %1</span> &nbsp; ").arg(phone);
        if (!email.isEmpty()) contact += QStringLiteral("<span>البريد: %1</span>").arg(email);
        QString ownerLine;
        if (!owner.isEmpty()) ownerLine = QStringLiteral("<div style='color:#52677b;font-size:9pt;margin-top:3px'>صاحب الوكالة: %1</div>").arg(owner);
        QString logoHtml;
        if (!logo.isEmpty())
            logoHtml = QStringLiteral("<img src='data:image/png;base64,%1' width='105' height='75'/>").arg(logo);
        return QStringLiteral(
            "<div class='masthead' style='border-bottom:3px solid #315875;padding:0 0 12px 0;margin-bottom:18px'>"
            "<table width='100%' border='0'><tr><td width='120' height='80' valign='middle'>%1</td>"
            "<td valign='middle'><div style='font-size:18pt;font-weight:bold;color:#173b59'>%2</div>%3"
            "<div style='font-size:8.5pt;color:#718096;margin-top:6px'>%4</div></td></tr></table></div>")
            .arg(logoHtml, name.isEmpty() ? QStringLiteral("تقسيط") : name, ownerLine, contact);
    }

    void openSettings() {
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("إعدادات التطبيق"));
        dialog.setLayoutDirection(Qt::RightToLeft);
        dialog.setMinimumSize(980, 620);
        dialog.resize(1080, 680);
        auto* dialogLayout = new QVBoxLayout(&dialog);
        auto* columns = new QGridLayout();
        columns->setHorizontalSpacing(18);
        columns->setVerticalSpacing(10);
        auto* generalBox = new QGroupBox(QStringLiteral("الإعدادات العامة"), &dialog);
        auto* agencyBox = new QGroupBox(QStringLiteral("بيانات الوكالة والشعار"), &dialog);
        auto* securityBox = new QGroupBox(QStringLiteral("حماية البرنامج"), &dialog);
        auto* generalForm = new QFormLayout(generalBox);
        auto* agencyForm = new QFormLayout(agencyBox);
        auto* securityForm = new QFormLayout(securityBox);
        generalForm->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
        agencyForm->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
        securityForm->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
        columns->addWidget(generalBox, 0, 0);
        columns->addWidget(agencyBox, 0, 1, 2, 1);
        columns->addWidget(securityBox, 1, 0);
        columns->setColumnStretch(0, 1);
        columns->setColumnStretch(1, 1);
        dialogLayout->addLayout(columns, 1);
        auto* limit = new QSpinBox(&dialog);
        auto* interestRate = new QDoubleSpinBox(&dialog);
        interestRate->setRange(0.0, 1000.0);
        interestRate->setDecimals(2);
        interestRate->setSuffix(QStringLiteral(" %"));
        interestRate->setValue(database_.scalarInt("SELECT CAST(COALESCE((SELECT value FROM settings WHERE key='default_interest_rate_basis_points'),'0') AS INTEGER);") / 100.0);
        limit->setRange(1, 1000000);
        limit->setValue(static_cast<int>(database_.scalarInt(
            "SELECT CAST(COALESCE((SELECT value FROM settings WHERE key='active_beneficiary_limit'),'1000') AS INTEGER);")));
        generalForm->addRow(QStringLiteral("الحد الأقصى للمستفيدين النشطين"), limit);
        generalForm->addRow(QStringLiteral("نسبة فائدة التقسيط الافتراضية"), interestRate);

        agencyForm->addRow(new QLabel(QStringLiteral("البيانات التي تظهر في الوصولات والتقارير"), &dialog));
        auto* agencyName = new QLineEdit(settingValue(QStringLiteral("agency_name")), &dialog);
        auto* agencyOwner = new QLineEdit(settingValue(QStringLiteral("agency_owner")), &dialog);
        auto* agencyRegistration = new QLineEdit(settingValue(QStringLiteral("agency_registration")), &dialog);
        auto* agencyAddress = new QLineEdit(settingValue(QStringLiteral("agency_address")), &dialog);
        auto* agencyPhone = new QLineEdit(settingValue(QStringLiteral("agency_phone")), &dialog);
        auto* agencyEmail = new QLineEdit(settingValue(QStringLiteral("agency_email")), &dialog);
        agencyName->setPlaceholderText(QStringLiteral("اسم الوكالة"));
        agencyOwner->setPlaceholderText(QStringLiteral("اسم الشخص الطبيعي أو المعنوي"));
        agencyRegistration->setPlaceholderText(QStringLiteral("رقم السجل التجاري"));
        agencyAddress->setPlaceholderText(QStringLiteral("العنوان الكامل"));
        agencyPhone->setPlaceholderText(QStringLiteral("رقم الهاتف"));
        agencyEmail->setPlaceholderText(QStringLiteral("البريد الإلكتروني"));
        agencyForm->addRow(QStringLiteral("اسم الوكالة"), agencyName);
        agencyForm->addRow(QStringLiteral("صاحب الوكالة / الشخص المعنوي"), agencyOwner);
        agencyForm->addRow(QStringLiteral("رقم السجل التجاري"), agencyRegistration);
        agencyForm->addRow(QStringLiteral("العنوان"), agencyAddress);
        agencyForm->addRow(QStringLiteral("الهاتف"), agencyPhone);
        agencyForm->addRow(QStringLiteral("البريد الإلكتروني"), agencyEmail);

        // The logo always occupies a fixed, non-growing preview slot. The same contain-fit
        // rule is used in print HTML so the logo cannot push or overlap agency text.
        auto* logoPreview = new QLabel(&dialog);
        logoPreview->setFixedSize(280, 160);
        logoPreview->setAlignment(Qt::AlignCenter);
        logoPreview->setWordWrap(true);
        logoPreview->setStyleSheet(QStringLiteral(
            "QLabel { background:#fff; border:1px dashed #8fa8bd; border-radius:8px; padding:8px; color:#60758a; }"));
        QByteArray agencyLogo = QByteArray::fromBase64(settingValue(QStringLiteral("agency_logo_png_base64")).toLatin1());
        const auto updateLogoPreview = [logoPreview, &agencyLogo] {
            QPixmap preview;
            if (!agencyLogo.isEmpty() && preview.loadFromData(agencyLogo, "PNG")) {
                logoPreview->setText(QString());
                logoPreview->setPixmap(preview.scaled(250, 130, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            } else {
                logoPreview->setPixmap(QPixmap());
                logoPreview->setText(QStringLiteral("مساحة الشعار\n280 × 160"));
            }
        };
        updateLogoPreview();
        auto* logoGuidance = new QLabel(
            QStringLiteral("المقاس الموصى به: 600 × 400 بكسل.\n"
                           "الصيغ المقبولة: PNG أو JPG فقط — الحجم الأقصى: 2 MB.\n"
                           "سيُعرض الشعار داخل مساحة ثابتة دون تمديد أو تداخل مع النص."));
        logoGuidance->setWordWrap(true);
        logoGuidance->setStyleSheet(QStringLiteral("color:#52677b; font-size:9pt; padding:4px;"));
        auto* chooseLogo = new QPushButton(QStringLiteral("اختيار شعار..."), &dialog);
        auto* clearLogo = new QPushButton(QStringLiteral("إزالة الشعار"), &dialog);
        auto* logoActions = new QHBoxLayout();
        logoActions->addWidget(chooseLogo);
        logoActions->addWidget(clearLogo);
        logoActions->addStretch();
        auto* logoPanel = new QVBoxLayout();
        logoPanel->setSpacing(6);
        logoPanel->addWidget(logoPreview, 0, Qt::AlignRight);
        logoPanel->addWidget(logoGuidance);
        logoPanel->addLayout(logoActions);
        agencyForm->addRow(QStringLiteral("شعار الوكالة"), logoPanel);
        connect(chooseLogo, &QPushButton::clicked, &dialog, [&] {
            const QString path = QFileDialog::getOpenFileName(&dialog, QStringLiteral("اختيار شعار الوكالة"),
                QDir::homePath(), QStringLiteral("صور PNG أو JPG (*.png *.jpg *.jpeg)"));
            if (path.isEmpty()) return;
            const QString suffix = QFile(path).fileName().section(QLatin1Char('.'), -1).toLower();
            if (suffix != QStringLiteral("png") && suffix != QStringLiteral("jpg") && suffix != QStringLiteral("jpeg")) {
                QMessageBox::warning(&dialog, QStringLiteral("صيغة غير مدعومة"),
                    QStringLiteral("اختر ملفاً بصيغة PNG أو JPG فقط."));
                return;
            }
            QFile source(path);
            if (!source.open(QIODevice::ReadOnly)) {
                QMessageBox::warning(&dialog, QStringLiteral("تعذر فتح الملف"), QStringLiteral("لا يمكن قراءة ملف الشعار."));
                return;
            }
            if (source.size() > 2 * 1024 * 1024) {
                QMessageBox::warning(&dialog, QStringLiteral("حجم الملف كبير"),
                    QStringLiteral("يجب ألا يتجاوز حجم الشعار 2 MB.\nيفضل استخدام صورة بحجم 600 × 400 بكسل."));
                return;
            }
            source.close();
            QImage image;
            if (!image.load(path)) {
                QMessageBox::warning(&dialog, QStringLiteral("صورة غير صالحة"), QStringLiteral("تعذر قراءة الصورة المختارة."));
                return;
            }
            if (image.width() > 4000 || image.height() > 4000) {
                QMessageBox::warning(&dialog, QStringLiteral("أبعاد الصورة كبيرة"),
                    QStringLiteral("الحد الأقصى لأبعاد الصورة 4000 × 4000 بكسل."));
                return;
            }
            image = image.scaled(1200, 700, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            QByteArray normalizedLogo;
            QBuffer buffer(&normalizedLogo);
            if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
                QMessageBox::warning(&dialog, QStringLiteral("تعذر حفظ الشعار"), QStringLiteral("تعذر تحويل الصورة إلى صيغة PNG."));
                return;
            }
            agencyLogo = normalizedLogo;
            updateLogoPreview();
        });
        connect(clearLogo, &QPushButton::clicked, &dialog, [&] {
            agencyLogo.clear();
            updateLogoPreview();
        });

        QSettings credentials(QStringLiteral("Taqsit"), QStringLiteral("Security"));
        auto* username = new QLineEdit(credentials.value(QStringLiteral("username")).toString(), &dialog);
        auto* currentPassword = new QLineEdit(&dialog);
        auto* newPassword = new QLineEdit(&dialog);
        auto* confirmPassword = new QLineEdit(&dialog);
        currentPassword->setEchoMode(QLineEdit::Password);
        newPassword->setEchoMode(QLineEdit::Password);
        confirmPassword->setEchoMode(QLineEdit::Password);
        securityForm->addRow(new QLabel(QStringLiteral("بيانات الدخول"), &dialog));
        securityForm->addRow(QStringLiteral("اسم المستخدم"), username);
        securityForm->addRow(QStringLiteral("كلمة المرور الحالية (للتغيير)"), currentPassword);
        securityForm->addRow(QStringLiteral("كلمة المرور الجديدة"), newPassword);
        securityForm->addRow(QStringLiteral("تأكيد كلمة المرور الجديدة"), confirmPassword);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
        dialogLayout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        try {
            if (username->text().trimmed().isEmpty())
                throw std::invalid_argument("اسم المستخدم لا يمكن أن يكون فارغاً.");
            const QString newPass = newPassword->text();
            const bool usernameChanged = username->text().trimmed() != credentials.value(QStringLiteral("username")).toString();
            if (!newPass.isEmpty() || usernameChanged) {
                const QByteArray salt = credentials.value(QStringLiteral("salt")).toString().toLatin1();
                if (passwordDigest(currentPassword->text(), salt) != credentials.value(QStringLiteral("password_hash")).toString())
                    throw std::invalid_argument("كلمة المرور الحالية غير صحيحة.");
            }
            if (!newPass.isEmpty()) {
                if (newPass.size() < 8 || newPass != confirmPassword->text())
                    throw std::invalid_argument("كلمة المرور الجديدة يجب أن تكون 8 أحرف على الأقل وأن يتطابق التأكيد.");
                const QByteArray newSalt = QByteArray::number(QRandomGenerator::global()->generate64(), 16);
                credentials.setValue(QStringLiteral("salt"), QString::fromLatin1(newSalt));
                credentials.setValue(QStringLiteral("password_hash"), passwordDigest(newPass, newSalt));
            }
            credentials.setValue(QStringLiteral("username"), username->text().trimmed());
            credentials.sync();
            if (credentials.status() != QSettings::NoError)
                throw std::runtime_error("تعذر حفظ بيانات الدخول.");
            beneficiaries_.setActiveLimit(limit->value());
            saveSetting(QStringLiteral("agency_name"), agencyName->text().trimmed());
            saveSetting(QStringLiteral("agency_owner"), agencyOwner->text().trimmed());
            saveSetting(QStringLiteral("agency_registration"), agencyRegistration->text().trimmed());
            saveSetting(QStringLiteral("agency_address"), agencyAddress->text().trimmed());
            saveSetting(QStringLiteral("agency_phone"), agencyPhone->text().trimmed());
            saveSetting(QStringLiteral("agency_email"), agencyEmail->text().trimmed());
            saveSetting(QStringLiteral("agency_logo_png_base64"), QString::fromLatin1(agencyLogo.toBase64()));
            const auto basisPoints = static_cast<int>(std::llround(interestRate->value() * 100.0));
            database_.execute("INSERT INTO settings(key,value,updated_at) VALUES('default_interest_rate_basis_points','" + std::to_string(basisPoints) + "',CURRENT_TIMESTAMP) ON CONFLICT(key) DO UPDATE SET value=excluded.value,updated_at=CURRENT_TIMESTAMP;");
            QMessageBox::information(this, QStringLiteral("تم الحفظ"), QStringLiteral("تم تحديث الإعدادات وبيانات الدخول. لن تتأثر العقود السابقة."));
        } catch (const std::exception& error) { showError(QStringLiteral("تعذر حفظ الإعدادات"), error); }
    }

    void postAdditionalPayment() {
        const auto contractId = selectedId(contractsTable_);
        if (contractId <= 0) {
            QMessageBox::information(this, QStringLiteral("اختر عقداً"), QStringLiteral("حدد العقد الذي تريد تسجيل الدفعة الإضافية له."));
            return;
        }
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("تسجيل دفعة إضافية"));
        dialog.setLayoutDirection(Qt::RightToLeft);
        auto* form = new QFormLayout(&dialog);
        auto* receipt = new QLineEdit(QStringLiteral("EXTRA-") + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-hhmmss")), &dialog);
        auto* amount = new QLineEdit(&dialog);
        auto* paidAt = new QDateEdit(QDate::currentDate(), &dialog);
        paidAt->setCalendarPopup(true);
        paidAt->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
        auto* method = new QComboBox(&dialog);
        method->addItem(QStringLiteral("نقداً"), QStringLiteral("cash"));
        method->addItem(QStringLiteral("تحويل بنكي"), QStringLiteral("bank_transfer"));
        method->addItem(QStringLiteral("بطاقة"), QStringLiteral("card"));
        auto* treatment = new QComboBox(&dialog);
        treatment->addItem(QStringLiteral("تخفيض الأقساط المتبقية بالتساوي"), static_cast<int>(taqsit::AdditionalPaymentTreatment::ReduceInstallments));
        treatment->addItem(QStringLiteral("تخفيض الرصيد الإجمالي فقط دون تغيير الأقساط"), static_cast<int>(taqsit::AdditionalPaymentTreatment::ReduceContractBalanceOnly));
        auto* notes = new QLineEdit(&dialog);
        form->addRow(QStringLiteral("رقم وصل الدفعة"), receipt);
        form->addRow(QStringLiteral("المبلغ (دج) *"), amount);
        form->addRow(QStringLiteral("التاريخ"), paidAt);
        form->addRow(QStringLiteral("طريقة الدفع"), method);
        form->addRow(QStringLiteral("طريقة تأثير الدفعة"), treatment);
        form->addRow(QStringLiteral("ملاحظات"), notes);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
        form->addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        try {
            const auto value = readAmount(amount, QStringLiteral("مبلغ الدفعة الإضافية"));
            taqsit::AdditionalPaymentService service(database_);
            const auto id = service.post({contractId, receipt->text().trimmed().toStdString(),
                paidAt->date().toString(Qt::ISODate).toStdString(), taqsit::Money(value),
                method->currentData().toString().toStdString(), notes->text().trimmed().toStdString(),
                static_cast<taqsit::AdditionalPaymentTreatment>(treatment->currentData().toInt())});
            refreshInstallments();
            refreshDashboard();
            QMessageBox::information(this, QStringLiteral("تم تسجيل الدفعة الإضافية"),
                QStringLiteral("رقم العملية: ") + QString::number(id));
        } catch (const std::exception& error) { showError(QStringLiteral("تعذر تسجيل الدفعة الإضافية"), error); }
    }

    void showAbout() {
        QMessageBox box(this);
        box.setWindowTitle(QStringLiteral("حول تقسيط"));
        box.setIcon(QMessageBox::Information);
        box.setText(QStringLiteral("<h2 style='color:#173b59'>تقسيط</h2><p>نظام إدارة المبيعات بالتقسيط والتحصيل</p><hr><p><b>تطوير:</b> Reda Halloub</p><p><a href='mailto:titouhalloub@gmail.com'>titouhalloub@gmail.com</a></p><p style='color:#20a6a1'>إدارة واضحة. تحصيل منظم.</p>"));
        box.setTextFormat(Qt::RichText);
        box.exec();
    }

    void showError(const QString& title, const std::exception& error) {
        QMessageBox::critical(this, title, QString::fromUtf8(error.what()));
    }

    taqsit::Database& database_;
    taqsit::BeneficiaryService beneficiaries_;
    taqsit::ContractService contracts_;
    QTableWidget* beneficiariesTable_ = nullptr;
    QLineEdit* beneficiaryFilter_ = nullptr;
    QTableWidget* contractsTable_ = nullptr;
    QLineEdit* contractFilter_ = nullptr;
    QTableWidget* installmentsTable_ = nullptr;
    QLineEdit* installmentFilter_ = nullptr;
    QTableWidget* obligationsTable_ = nullptr;
    QLineEdit* obligationFilter_ = nullptr;
    QComboBox* obligationKind_ = nullptr;
    QTableWidget* independentDebtsTable_ = nullptr;
    QLineEdit* independentDebtFilter_ = nullptr;
    QLabel* independentDebtsSummary_ = nullptr;
    QLabel* dashboardLabel_ = nullptr;
    QLabel* obligationsSummary_ = nullptr;
};

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Taqsit"));
    QApplication::setOrganizationName(QStringLiteral("Taqsit"));
    QApplication::setWindowIcon(QIcon(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("assets/taqsit.ico"))));
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (!QDir().mkpath(dataDir)) {
        QMessageBox::critical(nullptr, QStringLiteral("خطأ"), QStringLiteral("تعذر إنشاء مجلد بيانات التطبيق."));
        return 1;
    }
    try {
        const QString dbPath = QDir(dataDir).filePath(QStringLiteral("taqsit.sqlite"));
        taqsit::Database database(dbPath.toStdString());
        database.migrate();
        if (!authenticateUser()) return 0;
        MainWindow window(database);
        window.show();
        return app.exec();
    } catch (const std::exception& error) {
        QMessageBox::critical(nullptr, QStringLiteral("خطأ في تشغيل تقسيط"), QString::fromUtf8(error.what()));
        return 1;
    }
}
