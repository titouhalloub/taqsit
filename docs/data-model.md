# Data model (initial proposal)

All amounts are integer DZD stored in SQLite INTEGER columns. All tables use stable primary keys. Exact column constraints and migrations will be implemented and tested with the persistence layer.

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
- paid_amount_dzd (derived or maintained transactionally; one strategy must be selected consistently)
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

Allocation target integrity must be enforced by application services and, where practical, database constraints/triggers. Total active allocations for a payment must equal its amount, except for an explicitly modelled unallocated-credit workflow (not part of the initial scope).

### shortfall_events
- id
- source_installment_id (FK)
- source_payment_id (FK)
- shortfall_amount_dzd
- treatment (transfer_to_installment/defer_as_debt/keep_as_arrears)
- target_installment_id (nullable FK)
- deferred_debt_id (nullable FK)
- arrears_id (nullable FK)
- status
- created_at

Exactly one treatment target is valid for each event. For transfer, the target installment is operator-selected and must be valid. The event must not increase the original installment's outstanding amount after its shortfall has been transferred.

### deferred_debts
- id
- beneficiary_id (FK)
- contract_id (FK)
- source_shortfall_event_id (unique FK)
- original_amount_dzd
- outstanding_amount_dzd (or derive from debt allocations)
- created_at
- status

### arrears
- id
- beneficiary_id (FK)
- contract_id (FK)
- source_shortfall_event_id (unique FK)
- original_amount_dzd
- outstanding_amount_dzd (or derive from settlement allocations)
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
