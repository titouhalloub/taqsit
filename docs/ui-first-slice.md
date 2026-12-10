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
- Validation and service errors shown to the operator.

## Compatibility gate

Finding Qt 5.15 is not proof of Windows 7 or Android compatibility. This target is an initial desktop development path only. Before selecting a release toolchain, build and run the application on Windows 7 x86/x64 and Windows 11, and validate an Android UI target separately. No platform compatibility is claimed by this milestone.

## Next UI increments

1. Beneficiary details, editing rules, and audited archival.
2. Contract creation and installment schedule view.
3. Payment entry, with the three shortfall treatments always visible when a payment is partial.
4. Separate debt and arrears settlement screens.
