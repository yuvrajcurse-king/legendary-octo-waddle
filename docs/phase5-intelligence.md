# QUADREST 0.5.0 - Phase 5: advanced intelligence

| Module | What it does | Honest limits |
|---|---|---|
| `predict/thermal_forecast.h` | Fits a heat-soak curve T(t)=Tss+(T0-Tss)e^(-t/tau) to the last 3 min; forecasts +30/60/120 s with an error band that widens with the horizon; estimates time to the high limit | Shown only with >= 1 min of data, steady load, good fit (R2 >= 0.6) and plausible numbers. Assumes the load stays the same. A model, not a guarantee. Needs a temperature sensor |
| `predict/usage_profile.h` | Learns minutes per (weekday, hour, mode) locally; suggests the mode you usually use now | >= 45 min evidence and >= 60 % share. Only suggests; no program names stored; fed only while Task Detection is ON |
| `tuning/adaptive_tuner.h` | Records session outcomes; switches core restriction off if it measurably hurt, proposes only heavier apps if nothing helped, suggests monitoring-only after repeated regressions | Can only restrict (property-tested). Never overrides Safety Manager, fleet policy or the user |
| `bench/benchmark.h` | CPU (all logical processors) + memory throughput A/B, median of 3 runs with MAD noise band; sized from RAM, shorter on entry PCs, refused on battery / hot CPU / VM | Raw throughput, not FPS. Change counted only if > noise and > 3 % |
| `reports/history.h` | Local session history; reports as CSV, JSON (`quadrest.history/1`) and self-contained HTML | Numbers + hardware class only. Summary states how many sessions improved / regressed / showed no change |

UI: **Insights** page (4th page of the `Open ...` button): forecast, profile insight, self-tuning, benchmark (baseline / compare / clear), report exports.
Files in `%LOCALAPPDATA%\QUADREST\`: `history.tsv`, `tuner.tsv`, `usage.tsv`. Delete them to reset learning.
Editions (when enforcement is on): forecast = Pro (PredictiveAnalysis), report export = Pro (AdvancedReports). Beta: unlocked.
Verification: `tests/unit/test_phase5.cpp` (62 checks; ASan/UBSan and ThreadSanitizer clean on Linux). Windows build cross-compiled and linked; the Insights page and benchmark thread have not been run on real hardware.
