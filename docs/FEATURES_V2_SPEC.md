# Taqsit — Itemized Contracts, Additional Payments, and Branding

## Approved product behavior

### 1. Itemized contract lines
- A contract may contain one or more goods/services.
- Each line stores: description, original/cash price, financing interest rate, calculated interest amount, and installment sale price.
- The default interest rate is configurable in Settings and can be overridden per line.
- Interest is calculated in whole DZD using integer arithmetic and a documented rounding rule. The rate and calculated values are snapshotted on the contract line so later setting changes never rewrite old contracts.
- Contract total is the sum of line installment-sale prices. Down payment is deducted once at contract level; the remaining amount is scheduled.
- Existing single-description contracts remain readable without data loss. Migration creates a legacy line preserving the historical total as the line sale price and marks its historical rate as zero/legacy.

### 2. Additional payments
- Additional payments are separate from regular installment receipts and arrears/deferred-debt settlements.
- Each record stores contract, receipt/reference, date, amount, payment method, note, treatment, and reversal status.
- Treatment A: reduce_installments. Distribute the amount equally across every installment still outstanding at posting time. Use whole DZD; distribute remainder one dinar at a time in stable installment-sequence order. Never reduce an installment below its already-paid amount. Reject amounts that cannot be fully allocated.
- Treatment B: reduce_contract_balance_only. Reduce the contract outstanding balance without changing scheduled installment amounts or due dates.
- Keep an immutable allocation ledger so distribution is auditable and reversals restore exactly the original amounts. Do not silently rewrite historical regular receipts.
- Reports and dashboard totals distinguish regular payments from additional payments and avoid double-counting.

### 3. Branding
- Product name: Taqsit / تقسيط.
- Add a restrained modern logo using navy and teal, avoiding gradients and visual clutter.
- Show developer credit in About: Reda Halloub — titouhalloub@gmail.com.
- Include the logo in the application header, About dialog, and PDF report header. Keep the app usable if an image asset is unavailable.

## Engineering constraints
- Work on feat/itemized-contracts-extra-payments-branding, based on develop.
- Preserve the offline-first SQLite architecture and portable backup format.
- Use additive, transactional schema migrations; do not drop or rename existing columns.
- Add tests for interest calculation, line aggregation, both additional-payment modes, remainder distribution, paid-installment protection, and reversal.
- Build and test domain plus Windows x86/x64 packages before asking the user to install a new build.
- Do not merge into main without explicit user approval.