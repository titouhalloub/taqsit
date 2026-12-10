# Product requirements

## Purpose
Taqsit is a standalone, offline-first application for managing installment-based sales and collecting payments. Its initial locale is Algeria, with DZD as the currency and Arabic RTL as a first-class interface requirement.

## Users and operating assumptions
- Operated by a shop/business employee or owner on a local Windows computer.
- Must continue working without internet access.
- Data belongs to the local installation and is moved to another device only through an explicit export/import or backup/restore operation.
- A customer (beneficiary) may have more than one sale contract.

## Functional requirements

### Beneficiaries
- Create a beneficiary with an automatically assigned, stable identifier.
- Store full name, phone, address, registration date, and active/closed status.
- Enforce a configurable maximum number of active beneficiaries at creation time.
- Changing the limit must not alter existing records.
- Do not hard-delete a beneficiary with financial history; close/archive the record instead.

### Contracts
Each contract records the item/description, total sale price, down payment, financed balance, number of months, fixed monthly installment, first due date, and status.
- Validate that down payment is not negative or greater than the sale price.
- A beneficiary can own multiple contracts.
- Preserve the original contract terms and record any later adjustment as an auditable event.

### Installment schedule
- Generate dated monthly installments from the first due date.
- The schedule is the source of truth for due amounts, paid amounts, remaining amounts, and installment status.
- Handle month-end dates consistently and document the rule in code/tests.
- Derive remaining installment counts from actual schedule rows, not by dividing a balance by an installment amount.
- Ensure the schedule reconciles to the financed balance. If equal monthly installments cannot divide the balance exactly, distribute the integer-DZD remainder deterministically across installments and disclose the rule.

### Payments and allocation
- Record payment date, amount, method, contract, allocation(s), receipt number, and notes.
- Support full and partial payments.
- A payment may be allocated across one or more due items only through explicit allocation records.
- Never silently overwrite or delete a posted payment. Corrections must create auditable reversal/adjustment records.
- A receipt must show the amount actually received, date, beneficiary, contract, and allocation summary.

### Shortfalls: mandatory three-way choice
When an installment is underpaid, present all three choices:
1. **Add to another installment:** operator selects the target installment; add the shortfall to that installment's amount due. Do not assume it must be the next installment.
2. **Defer as separate debt:** create a distinct debt item. It can later be paid in full or by partial independent payments.
3. **Keep as arrears:** leave the shortfall as an outstanding arrears balance without attaching it to another installment or converting it to a separate debt.

Record the chosen treatment, source installment, shortfall amount, target installment or debt where applicable, actor/operator if available, timestamp, and subsequent settlements/corrections. Enforce invariants so the same shortfall cannot be represented in two active balances.

### Dashboard and reports
- Dashboard: beneficiary count, total contracted sales, collected amount, and outstanding balance.
- Individual and aggregate reports with date-range and status filters.
- Printable A4 reports and PDF export.
- Independent payment receipt printing/export.
- Report totals must reconcile to ledger data and clearly distinguish principal/contract balance, separate deferred debts, and arrears.

### Settings and data portability
- Configurable active-beneficiary limit.
- Local backup to a user-selected folder or removable drive.
- Restore must validate the backup before replacing live data.
- Provide integrity checks and clear success/failure messages.
- Define a versioned portable export format for manual Windows/Android transfer. No automatic cloud sync.

## Non-functional requirements
- Offline operation after installation.
- SQLite persistence with transactional writes and foreign-key enforcement.
- Integer DZD storage.
- Arabic RTL layout; dates and number formatting must be consistent.
- Accessible keyboard navigation and clear validation errors.
- No financial record may be silently lost.
- Automated tests for money arithmetic, installment schedules, partial-payment paths, backup validation, and migration behavior.

## Out of scope for the initial release
- Online payment collection.
- Cloud accounts or automatic synchronization.
- Multi-user concurrent remote access.
- Automatic exchange rates or non-DZD accounting.
