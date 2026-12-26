# MSIX Validation Report — QUADREST

**Package:** `release/QUADREST-WPF_0.8.0.0_x64.msix` (rebuilt from audited content + fixed manifest)  
**Date:** 2026-12-26  
**Host:** Linux (Kali) — Windows App SDK tools not installed.

## Executed checks (real)

| Check | Result | Evidence |
|---|---|---|
| Source artifact present | PASS | `QUADREST-WPF_0.8.0.0_x64.msix` (508,928 bytes) found in workspace root |
| MSIX is zip/Open Packaging structure | PASS | `unzip` extracted successfully |
| Required package files present | PASS | AppxManifest.xml, AppxBlockMap.xml, [Content_Types].xml, QUADREST.exe, QuadrestWpf.exe, QuadrestWpf.exe.config, QuadrestEngine.dll, AdsJumboWinForm.dll, all 6 logo assets |
| Manifest parses (XML) | PASS | inspected; key fields readable |
| Manifest identity values present | PASS (placeholder) | `Quadrest.App` / `CN=Quadrest` / `0.8.0.0` / x64 |
| Manifest executable exists in package | PASS | `QUADREST.exe` present |
| Logo assets referenced exist | PASS | all 6 assets present |
| Entry point | PASS | `Windows.FullTrustApplication` (expected for Win32/WPF full-trust) |
| Capabilities | PASS (minimal) | `runFullTrust` only |
| Firewall extension removed (source fix) | PASS | rebuilt package manifest has no `windows.firewallRules` |
| Executable architecture (static) | PASS/WARN | `QUADREST.exe` x64 .NET, `QuadrestWpf.exe` x64 .NET, `QuadrestEngine.dll` x64 native; `AdsJumboWinForm.dll` **x86 .NET** (mismatch risk) |
| QUADREST.exe == QuadrestWpf.exe | PASS | identical SHA256 |
| Package unsigned | EXPECTED | no `AppxSignature.p7x` / CI catalog (Store ingestion package) |
| Rebuilt package hash | PASS | SHA256 `0698df2657655c9f863f2db8a6516e51145104c3c58be431e6d50f982ce0abc6` (`release/QUADREST-WPF_0.8.0.0_x64.msix`) |
| C# WPF source build (local) | PASS | `dotnet build desktop_wpf/Quadrest.csproj -c Release` succeeded on Linux (previously executed) |

## Not executed (blocked / unavailable on this Linux machine)

| Check | Status | What is needed |
|---|---|---|
| `makeappx.exe pack/verify` | NOT RUN | Windows SDK on Windows |
| `signtool verify` | NOT RUN | Windows SDK (and signature not present/expected) |
| Windows App Certification Kit (WACK) | NOT RUN | Windows with WACK installed |
| `Add-AppxPackage` install test | NOT RUN | Windows (Admin) |
| App launch/runtime smoke | NOT RUN | Windows desktop session |
| MSIX sandbox behavior / file-registry access | NOT RUN | Windows |
| StartupTask runtime behavior | NOT RUN | Windows |
| Advertising runtime (AdsJumbo) | NOT RUN | Windows + network + AdsJumbo account/config; also blocked by x86 DLL in x64 process |
| Partner Center package upload validation | NOT RUN | Partner Center access + real identity |

## Findings

- **PASS:** package structure/files/manifest/assets/entry point/capabilities are sane for a full-trust WPF MSIX.
- **FIXED:** unnecessary firewall rule removed from manifest (rebuilt package).
- **BLOCKER:** real Partner Center identity not provided (`Quadrest.App` / `CN=Quadrest` are placeholders).
- **RISK:** `AdsJumboWinForm.dll` is x86 while app is x64 — likely ad load failure; core app has defensive catch but ad feature may be broken/incompatible.
- **BLOCKER for “certified”:** WACK not run; Microsoft Store certification cannot be claimed.

## Commands to run on Windows

```powershell
# verify
powershell -ExecutionPolicy Bypass -File store\VERIFY_MSIX.ps1 -Msix release\QUADREST-WPF_0.8.0.0_x64.msix

# install smoke (unsigned local package requires appropriate signing/cert trust; Store package is Store-signed)
powershell -ExecutionPolicy Bypass -File store\TEST_INSTALLATION.ps1 -Msix release\QUADREST-WPF_0.8.0.0_x64.msix

# WACK (example path varies by SDK)
& "C:\Program Files (x86)\Windows Kits\10\App Certification Kit\appcert.exe" test -appxpackagepath (Resolve-Path release\QUADREST-WPF_0.8.0.0_x64.msix) -reportoutputpath .\wack-report.xml
```
