# Desktop UI — first implementation slice

The first desktop screen is a deliberately small vertical slice: an Arabic right-to-left beneficiary list and beneficiary creation. It uses the existing `BeneficiaryService`; beneficiary identifiers, active-limit enforcement, persistence, and audit writes remain in the application layer.

## Build

The desktop target is optional and is built when Qt 5.15 Widgets is available:

```sh
cmake -S . -B build -DTAQSIT_BUILD_DESKTOP_UI=ON
cmake --build build
```

The default core-only build remains available for environments without Qt.

## Current scope

- Local SQLite database in the operating system's application-data directory.
- Arabic RTL main window and create-beneficiary dialog.
- Audited beneficiary archival with a mandatory reason.
- Contract creation for the selected active beneficiary, including total price, down payment, monthly installment count, and first due date.
- Read-only contract list and installment schedule view for the selected beneficiary/contract.
- Read-only beneficiary table showing number, name, phone, address, and active/archived status.
- Installment payment entry with receipt number, date, method, and an explicit choice among all three shortfall treatments for partial payments.
- The shortfall panel appears when the entered payment is below the selected installment's outstanding balance; transfer requires choosing a different installment in the same contract.
- Installment list amounts reflect active shortfall reclassification so a shortfall is not counted again on its source installment.
- Validation and service errors shown to the operator.

## Compatibility gate

Finding Qt 5.15 is not proof of Windows 7 or Android compatibility. This target is an initial desktop development path only. Before selecting a release toolchain, build and run the application on Windows 7 x86/x64 and Windows 11, and validate an Android UI target separately. No platform compatibility is claimed by this milestone.

## Next UI increments

1. Beneficiary details, editing rules, and audited archival.
2. Contract creation and installment schedule view.
3. Separate debt and arrears settlement screens, including partial settlement history.
4. Payment reversal/correction workflows with mandatory reasons and audit history.


## Obligation settlement UI

- A dedicated table switches between deferred debts and arrears.
- Each row shows beneficiary, contract, original amount, posted settlements, outstanding balance, and status.
- The operator can post a full or partial settlement with receipt number, date, and payment method.
- The application service validates the outstanding balance and records the payment allocation and audit events atomically.
- The remaining balance is refreshed after posting; settled obligations remain visible in the list with a localized settled status.


## Completed desktop workflows

The desktop screen now also provides:

- A dashboard summary of active beneficiaries, contracted sales, collected amounts, and remaining balance.
- Payment history with reversal by mandatory reason and PDF receipt export.
- A date-range and status-filtered collection report with A4 PDF export.
- Settings for the active-beneficiary limit.
- Portable `.taqsit` backup/export and validated restore/import. Restore creates a safety snapshot before replacing the open database.

## Build status and remaining release checks

The CI workflow installs Qt Widgets and PrintSupport, builds both the application core and the desktop UI, and runs the domain/storage tests. A successful CI run is not a substitute for Windows 7/Windows 11 device smoke tests. The Android application packaging and mobile layout are not yet implemented.
