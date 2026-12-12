# Android application plan

## Goal
Deliver a native Android APK for Taqsit while preserving the existing Windows desktop application and the shared C++ accounting/storage core.

## Architecture
- Keep `src/domain`, `src/application`, and `src/storage` as the only authority for accounting rules and persisted data.
- Add a Qt 6 Quick/QML mobile presentation target. Do not reuse the Qt Widgets desktop window on a phone.
- Use Android's application-private writable directory for the SQLite database.
- Keep the app offline-first. No account, server, cloud sync, or automatic synchronization is introduced.
- Reuse the versioned `.taqsit` SQLite backup format. Android import/export must use Android document-picker/Storage Access Framework integration; never assume arbitrary filesystem paths.
- Use Android share/export for PDFs first. Desktop QPrintSupport is not part of the Android target.

## Mobile UX
- Arabic-first RTL layout, touch-sized controls, bottom navigation, and card-based lists.
- Initial navigation: الرئيسية، المستفيدون، العقود، التحصيل، المزيد.
- Dashboard and all balances must be derived from database/application services, not duplicated accounting formulas in QML.
- Payment entry must expose all three shortfall treatments and require an explicit destination installment for transfer.
- Receipts/reports should be exportable as PDF and shareable from Android.

## Delivery milestones
1. Android Qt Quick target, app-private SQLite path, and CI APK artifact.
2. Functional beneficiary and contract browsing/creation screens backed by existing services.
3. Payment collection, partial-payment treatment, separate debt/arrears settlement, and receipt details.
4. Dashboard/reporting, settings, and Android backup/restore through document URIs.
5. Cross-platform `.taqsit` transfer tests, device smoke tests, and signed release APK.

## Compatibility and data safety
- Windows remains on its existing Qt 5.15/MinGW workflow.
- Android is a separate Qt 6 toolchain target; do not force a Qt migration on the desktop build.
- Never alter schema or financial calculations merely to fit the mobile UI. Add tested migrations only when genuinely required.
- Do not claim Android support based on CI compilation alone; install and exercise the APK on a physical Android device before release.
