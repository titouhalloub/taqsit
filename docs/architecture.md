# Architecture and implementation decisions

## Proposed structure
Use a shared application core with a local SQLite database and thin platform-specific UI/build targets.

Initial technology candidate: Qt 5.15 with C++ and SQLite. This is a candidate, not a compatibility guarantee. Qt version, compiler toolchain, runtime dependencies, packaging, and Android SDK/NDK versions must be pinned after a proof-of-build matrix.

## Layers
1. **Presentation** — Arabic-first RTL screens, validation, navigation, print previews.
2. **Application services** — beneficiary, contract, schedule, payment, reporting, and backup use cases.
3. **Domain** — integer-money types and deterministic financial rules; no UI or database dependencies.
4. **Persistence** — SQLite repositories, migrations, transactions, and integrity checks.
5. **Platform adapters** — file dialogs, printing/PDF, backup paths, and Android storage/export.

Domain calculations must be deterministic and independently unit-testable. UI code must not implement accounting arithmetic.

## Persistence
- SQLite database stored in the application's writable data directory.
- `Database` opens SQLite in full-mutex mode, enables foreign keys on every connection, and applies the initial schema in a transaction.
- `PRAGMA user_version` is the migration version; version 1 creates the core tables, indexes, and allocation/source validation triggers.
- Use transactions for posting a payment and its allocations/shortfall treatment; `BeneficiaryService` enforces the configurable active-beneficiary limit and archives instead of deleting. `ContractService` validates terms and creates the complete installment schedule atomically. `PaymentService::postInstallmentPayment` posts an installment payment and its shortfall treatment in one `BEGIN IMMEDIATE` transaction. `PaymentService::postObligationSettlement` supports partial and full settlement of deferred debts and arrears. Each service writes its business records and audit entries in the same transaction.
- Store timestamps in a documented canonical representation; display localized dates separately.
- Store all monetary amounts as signed 64-bit integer DZD (with domain validation preventing invalid negative amounts where inappropriate).

## Platform strategy and compatibility gate
Targets:
- Windows 7 x86
- Windows 7 x64
- Windows 11 x64
- Android APK (architecture/API levels to be selected after build environment validation)

Windows 7 is a legacy target. Modern Qt releases and modern compilers may not support it. Before choosing the final Qt/compiler combination, build a minimal SQLite + RTL UI proof on each Windows target. Record:
- exact Qt version and compiler/runtime;
- architecture and minimum OS;
- installer/runtime dependencies;
- successful startup, database CRUD, printing/PDF, and backup tests.

Do not label a build Windows 7-compatible based solely on compilation on a newer Windows machine. If a single toolchain cannot support both Windows 7 and Android, keep the domain and persistence layers shared and use compatible platform build configurations.

## Security and data integrity
- No network service is required for normal operation.
- Validate imported files before applying them.
- Use atomic backup/restore procedures and preserve the prior database until restore validation succeeds.
- Do not log unnecessary personal data.
- Audit financial corrections instead of destructive edits.

## Milestones
1. Specification and domain invariants.
2. Build/toolchain proof and repository skeleton.
3. SQLite schema, migrations, repositories, and domain tests.
4. Beneficiaries, contracts, and schedule UI.
5. Payments, allocations, all three shortfall treatments, and receipts.
6. Reports, settings, backup/restore, and portable export.
7. Windows packaging and compatibility verification.
8. Android packaging and cross-platform transfer tests.
