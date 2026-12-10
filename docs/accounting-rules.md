# Accounting rules and invariants

## Money representation
Use integer DZD throughout. Never use binary floating-point for monetary values. Validate inputs at the UI boundary and again in domain/application services.

## Contract arithmetic
- Total price = down payment + financed balance.
- Down payment must be between zero and total price, inclusive.
- The sum of scheduled installment amounts must equal the financed balance exactly.
- For a remainder that cannot be divided evenly, distribute the extra one-dinar units deterministically among installments (for example, earliest installments first). The selected rule must be visible in tests and reports.
- Due dates are generated from the first due date using a documented month-end rule.

## Payment posting
Posting a payment is one atomic transaction:
1. Validate the payment amount and contract.
2. Determine the explicit target installment/debt/arrears allocation.
3. Create the payment and allocation rows.
4. If the installment remains underpaid, compute the shortfall exactly once.
5. Require one of the three shortfall treatments below.
6. Create the treatment event and target record/update.
7. Recompute or validate affected balances.
8. Commit only if all invariants hold.

## Three mandatory shortfall treatments

Example: scheduled installment is 10,000 DZD and the customer pays 7,000 DZD. The shortfall is 3,000 DZD.

### A. Add shortfall to another installment
- Operator chooses the destination installment from eligible installments; it is not automatically the next one.
- Increase the selected installment's amount due by 3,000 DZD (or represent the adjustment as a separately auditable due adjustment).
- The source installment is considered settled only to the extent actually paid; the transferred shortfall must not remain simultaneously counted as source arrears.
- Record source, destination, amount, and timestamp.

### B. Defer as a separate debt
- Create a distinct 3,000 DZD debt linked to the beneficiary, contract, and source shortfall event.
- This debt is independent of the regular installment schedule.
- Allow later full or partial payments against it.
- Outstanding debt = original debt less valid settlement allocations.

### C. Keep as arrears
- Keep the 3,000 DZD outstanding as arrears linked to the original installment.
- Do not attach it to another installment and do not create a deferred-debt item.
- Allow explicit later settlement and show it in arrears reporting.

## No double counting
At any moment, a shortfall belongs to exactly one active treatment:
- transferred adjustment on the chosen destination installment; OR
- separate deferred debt; OR
- arrears.

It must not simultaneously increase a destination installment and remain as arrears/deferred debt. Reversal or changing a treatment requires an auditable reversal of the prior treatment before applying a replacement.

## Partial settlement
Deferred debts and arrears may be settled in multiple payments. Every settlement creates an allocation record. The outstanding amount must never become negative.

## Corrections
Posted payments are immutable business events. Correct them by a reversal/adjustment with a reason and audit record. Recompute all affected allocations and balances in a single transaction.

## Reconciliation
Reports should separately expose:
- regular installment amounts outstanding;
- transferred shortfall adjustments included in selected installment dues;
- separate deferred-debt balances;
- arrears balances;
- total collected payments.

The total outstanding must count each obligation once and only once.


## Implemented payment-service behavior

The current application service posts one payment against one installment in a single SQLite transaction. A partial payment requires exactly one treatment choice. It records the payment, allocation, shortfall event, source reclassification, selected destination/debt/arrears record, and audit entries before committing.

For a transfer, the destination installment's scheduled amount is increased and the transfer is retained as an adjustment row. The source installment is reclassified by a negative adjustment so its unpaid portion is not counted twice.

Deferred debts and arrears can each receive multiple settlement payments. Their remaining balances are derived from the original obligation amount less allocations belonging to posted payments. The status changes to settled only when the derived balance reaches zero.

The current service scope is deliberately one installment per receipt. Reversal/correction workflows and multi-target receipt splitting remain separate implementation work.
