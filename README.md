# Taqsit

Offline-first installment-sales management for Algeria.

Taqsit manages beneficiaries, sales contracts, fixed monthly installments, partial payments, arrears, receipts, reports, and verified local backups. The application is designed for DZD and Arabic RTL workflows.

## Product decisions

- Local SQLite database; no account, cloud, or automatic synchronization required.
- Fixed monthly installment schedule.
- Manual backup/restore and a portable export format for moving data between Windows and Android.
- Windows targets: Windows 7 (x86 and x64) and Windows 11, subject to build and real-device compatibility testing.
- Android APK is a planned deliverable.
- Money is stored as integer DZD values, never floating-point values.
- A beneficiary may have multiple contracts. Financial history is retained; records with history are closed/archived rather than deleted.

## Partial-payment policy

Whenever a payment is less than the amount due, the operator must be offered all three choices:

1. Add the shortfall to another installment selected by the operator.
2. Defer the shortfall as a separate debt, payable later in full or in parts.
3. Leave the shortfall as arrears, visible until explicitly settled.

The shortfall must never disappear or be counted twice. Every decision and subsequent correction is auditable.

## Planned modules

Dashboard · Beneficiaries · Contracts · Installment schedule · Payments · Shortfalls & arrears · Reports · Settings · Backup/restore.

## Repository layout

- `docs/`: product requirements, architecture, data model, accounting rules, and test strategy.
- `src/`: application source (introduced in implementation milestones).
- `tests/`: automated tests.

See [Project requirements](docs/requirements.md), [Architecture](docs/architecture.md), [Data model](docs/data-model.md), [Accounting rules](docs/accounting-rules.md), and [Test plan](docs/test-plan.md).

## Development status

The C++/SQLite application core and automated tests are in place. The Qt Widgets desktop screen now supports Arabic RTL beneficiary listing, creation, audited archival, contract creation, and installment schedule viewing. The desktop target is built in CI when Qt 5.15 Widgets is available. Contract, payment, reporting, backup, and Android screens remain in progress. Platform compatibility—especially Windows 7 x86—will be claimed only after reproducible builds and tests on the target operating systems.
