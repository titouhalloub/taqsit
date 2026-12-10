# Data model (initial proposal)

All amounts are integer DZD stored in SQLite INTEGER columns. All tables use stable primary keys. The SQLite schema is implemented in `src/storage/database.cpp`; `PRAGMA user_version` records schema version 2 and migrations run transactionally.

## Core tables

### app_meta
Application metadata such as database UUID, schema version, creation time, and export-format version.

### settings
Key/value settings including active-beneficiary limit, locale, and receipt/report preferences. Settings changes are audited where they affect business rules.

### beneficiaries
- id
- beneficiary_number (unique human-readable sequence)
- full_name
- phone
- address
- registered_at
- status (active/closed)
- created_at, updated_at

### contracts
- id
- contract_number (unique)
- beneficiary_id (FK)
- item_description
- total_price_dzd
- down_payment_dzd
- financed_balance_dzd
- installment_count
- installment_amount_dzd (nominal amount; schedule rows remain authoritative)
- first_due_date
- status
- created_at, updated_at

### installments
- id
- contract_id (FK)
- sequence_number
- due_date
- scheduled_amount_dzd
- paid_amount_dzd (maintained transactionally with allocations)
- status
- unique(contract_id, sequence_number)

### payments
- id
- receipt_number (unique)
- contract_id (FK)
- paid_at
- amount_dzd
- payment_method
- notes
- status (posted/reversed)
- created_at

### payment_allocations
- id
- payment_id (FK)
- target_type (installment/deferred_debt/arrears)
- target_id
- amount_dzd
- created_at

SQLite insert/update triggers currently validate that allocation targets exist and belong to the same contract as the payment. Application services must additionally enforce available balances and total allocation reconciliation. Total active allocations for a payment must equal its amount, except for an explicitly modelled unallocated-credit workflow (not part of the initial scope).

### installment_adjustments
- id
- installment_id (FK)
- shortfall_event_id (FK)
- amount_dzd (signed; negative reclassifies the source obligation, positive records the transfer destination)
- kind
- status
- created_at

For a transfer, the destination installment's scheduled amount is increased and the positive adjustment preserves the audit trail. Outstanding installment balances use the scheduled amount, negative active reclassifications, and posted payment allocations. Positive transfer-in rows are audit evidence and are not added a second time to the balance.

### shortfall_events
- id
- source_installment_id (FK)
- source_payment_id (FK)
- shortfall_amount_dzd
- treatment (transfer_to_installment/defer_as_debt/keep_as_arrears)
- target_installment_id (nullable FK)
- status
- created_at

The matching `deferred_debts` or `arrears` row points back to the event through its unique `source_shortfall_event_id`. A transfer instead stores its explicitly selected `target_installment_id`. The event's CHECK constraint requires the transfer target and forbids it for the other two treatments; the source payment is unique so one payment cannot create duplicate shortfall events.

Exactly one treatment target is valid for each event. For transfer, the target installment is operator-selected and must be valid. The event must not increase the original installment's outstanding amount after its shortfall has been transferred.

### deferred_debts
- id
- beneficiary_id (FK)
- contract_id (FK)
- source_shortfall_event_id (unique FK)
- original_amount_dzd
- outstanding balance is derived from original amount less valid settlement allocations; it is not stored as a second source of truth
- created_at
- status

### arrears
- id
- beneficiary_id (FK)
- contract_id (FK)
- source_shortfall_event_id (unique FK)
- original_amount_dzd
- outstanding balance is derived from original amount less valid settlement allocations; it is not stored as a second source of truth
- status
- created_at

### audit_log
- id
- entity_type
- entity_id
- action
- before_json
- after_json
- reason
- created_at

## Accounting integrity
- Never use floating-point columns for money.
- Payment allocations cannot exceed the posted payment amount.
- A payment cannot be allocated beyond the outstanding amount of its target.
- A shortfall event must have exactly one treatment and one corresponding target.
- Deferred debt and arrears balances must reconcile to their originating shortfall and subsequent settlements.
- A reversal must reverse allocations and related effects transactionally and retain the original records.
- Prefer deriving balances from immutable ledger/allocation rows; if cached totals are stored for performance, update them in the same transaction and test them against recomputed totals.
