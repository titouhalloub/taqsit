# Test plan

## Domain unit tests
- Integer DZD arithmetic, zero values, invalid negatives, and large values.
- Down payment and financed-balance reconciliation.
- Installment schedule totals equal financed balance for divisible and non-divisible amounts.
- Month-end and leap-year due-date behavior.
- Remaining installment count is derived from schedule state, not balance division.

## Payment and shortfall tests
For a 10,000 DZD installment with a 7,000 DZD payment, verify each option independently:
1. Transfer 3,000 DZD to an operator-selected later installment; verify the source shortfall is not also present in arrears/debt.
2. Create a separate 3,000 DZD deferred debt; settle it in multiple partial payments and verify the outstanding balance.
3. Keep 3,000 DZD as arrears; verify it remains visible and can be settled later.

Also test:
- Full payment and exact payment.
- Multiple partial payments against one installment.
- Invalid or already-settled transfer target.
- Payment allocation exceeding payment amount or target balance.
- Attempted double treatment of the same shortfall.
- Reversal and re-posting with a full audit trail.
- Transaction rollback if any step fails.

## Persistence tests
- Foreign keys enabled on each connection.
- Schema migration from every supported prior schema version.
- Unique beneficiary, contract, and receipt numbers.
- Recomputed balances match stored/cached balances.
- Database integrity check.

## Backup and portability tests
- Create backup while idle and with a consistent database snapshot.
- Reject truncated, malformed, incompatible, or checksum-invalid backups.
- Restore failure leaves the original database untouched.
- Export/import preserves identifiers, balances, payments, and audit history.
- Manual Windows-to-Android and Android-to-Windows round trip.

## UI and platform acceptance
- Arabic RTL alignment, keyboard navigation, validation, and readable number/date formatting.
- Receipt and A4 report print/PDF output.
- Windows 7 x86, Windows 7 x64, and Windows 11 smoke tests on real target environments.
- Android install, local database, backup/export, and restore/import tests.

## Release gate
No platform is declared supported until its packaged build passes startup, CRUD, payment posting, backup/restore, and printing/export smoke tests on the target OS/device.
