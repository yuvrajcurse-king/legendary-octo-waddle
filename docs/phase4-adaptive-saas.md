# QUADREST 0.4.0 - Phase 4: adaptive hardware layer, safe optimization, SaaS foundation

## 1. One product, every PC: how adaptation works
`HardwareProfile` (what this PC is) + `PowerContext` (battery / AC) -> `deriveAdaptivePolicy()` -> every tunable. Each value comes with a reason shown in the UI ("How QUADREST adapted to this PC").

| PC situation | What changes | Why |
|---|---|---|
| Entry tier (<=4 logical CPUs, <6 GB RAM, or 8 GB on HDD) | polling 2 s, process scan 4 s, memory advice earlier (8/16/25 % of RAM), no CPU affinity, max 8 changes | QUADREST must be cheapest where the PC is weakest |
| Big RAM (>= 24 GB) | memory thresholds are absolute (clamped 2 / 4 / 8 GB), not percentages | 5 % of 128 GB is not "critical" |
| HDD / SATA / NVMe system drive | disk-latency warning >= 40 / 15 / 8 ms | latency is normal on HDD, noticeable on NVMe |
| Laptop | higher thermal warning levels, polling slower on battery, affinity off on battery, 5 s polling at <=20 % battery | thin chassis run hot; save power |
| Hybrid CPU (P+E) | background apps may only use efficiency cores; foreground never pinned; Win10 gets a caution | Windows 11 Thread Director owns placement |
| Multi-CCD / multi-L3 CPU | background apps confined to the last cache domain | keep the first domain free for the foreground app |
| >64 logical CPUs (processor groups) | affinity control off | classic affinity API reaches group 0 only |
| Virtual machine | monitoring-only | the host schedules threads |
| Windows 10 < 1709 | no EcoQoS | API not available |
| iGPU only / iGPU + dGPU / multi-GPU | per-adapter monitoring, per-type thermal limits | existing Phase 2 matching + new limits |
| No temperature source | thermal analysis skipped, never guessed | honesty rule |

Capability matrix: `evaluateCapabilities()` lists every feature as Full / Limited / Unavailable with the reason (shown in the UI).

## 2. Active optimization (user-approved, reversible)
Only on the **Adaptive** page. Flow: Build Plan -> untick anything -> Apply Selected (consent dialog) -> Restore Defaults.
Actions: lower priority (Normal -> Below normal), EcoQoS efficiency mode, core subset (only when the CPU is contended and not on battery / anti-cheat).
Targets: optional background apps of the chosen mode only (browser, chat, launcher, cloud sync...). Never: system, security, anti-cheat, games, the foreground app, unknown programs, QUADREST itself.
Guarantees (tested): consent first; Safety Manager re-validates; write-ahead undo journal; pid + creation-time identity; only default settings are changed; read-back verification; safe mode after 3 failures or one failed restore; foreground handoff releases a program at once; session auto-expires; restore on exit / shutdown; crash recovery on next start.

## 3. SaaS foundation (what exists, what does not)
Exists: editions + entitlement matrix (Free/Pro/Team/Enterprise; safety is never gated; `kEnforceEditions=false` in the beta), offline signed licenses (`QL1`), signed fleet policies (`QP1`, restrict-only, property-tested), consent-gated anonymous outbox, hardware-class cohort key, `quadrest.optsession/1` export, vendor tool `scripts/issue_license.py`.
Does **not** exist: any network code, accounts, payments, a cloud console. `NullTransport` sends nothing.
Files: `%LOCALAPPDATA%\QUADREST\license.key`, `%PROGRAMDATA%\QUADREST\fleet-policy.key` (deploy by GPO/Intune). Without a vendor key in `engine/saas/vendor_key.h` every token is rejected (everything runs as Free/unmanaged).
Device-bound licenses (`dev` field) are not usable yet (no device-id binding in the UI); issue unbound licenses for now.

Future cloud API sketch: `POST /v1/sessions` (optsession payloads), `GET /v1/policy` (returns a signed QP1 token), `POST /v1/license/activate` (returns a signed QL1 token). The client already verifies everything offline, so the backend only issues and aggregates.

## 4. Compatibility matrix (verification status)
| Area | Status |
|---|---|
| Policy / planner / controller / SaaS logic | unit-tested on Linux under ASan+UBSan with simulated PCs (netbook, laptop, hybrid, multi-CCD, 96-thread, VM) |
| Whole project | cross-compiled and linked for Windows x64 with zig/clang (no errors); MSVC and MinGW not re-run here |
| Win32 calls (affinity / priority / EcoQoS / CNG / CPUID / topology cache query) | compile-checked, **not run on real hardware yet** |
| Intel / AMD / hybrid / multi-CCD / Win10 / Win11 / laptop / VM | logic simulated; real-machine test pending - please report |
| AMD ADL, Intel IGCL | as in 0.3 (ADL unverified, IGCL not implemented) |
