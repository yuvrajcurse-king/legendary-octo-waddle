# MSIX Audit — QUADREST

**Audited artifact (existing):** `QUADREST-WPF_0.8.0.0_x64.msix` (508,928 bytes, SHA256 recorded in validation report)  
**Audit date:** 2026-12-26  
**Audit environment:** Linux (Kali) — package inspected by extraction (`unzip`) and file/manifest analysis. Windows-only certification tools (MakeAppx pack verification, SignTool verify, WACK, Add-AppxPackage) were **not** available on this machine; see Validation Report for executed vs. not-executed checks.

## 1. Package contents (extracted)

| File | Size (bytes) | Notes |
|---|---:|---|
| `AppxManifest.xml` | 2984 | Present |
| `AppxBlockMap.xml` | (present) | Present, SHA256 block hashes |
| `[Content_Types].xml` | (present) | Present |
| `QUADREST.exe` | 70144 | PE32+ x64 .NET GUI (Mono/.Net assembly) — **identical** to `QuadrestWpf.exe` (same SHA256) |
| `QuadrestWpf.exe` | 70144 | PE32+ x64 .NET GUI — build output name |
| `QuadrestWpf.exe.config` | 174 | .NET Framework 4.8 `supportedRuntime` |
| `QuadrestWpf.pdb` | 39468 | Debug symbols (not required for Store; harmless) |
| `QuadrestEngine.dll` | 494592 | PE32+ x64 native DLL (C ABI engine) |
| `AdsJumboWinForm.dll` | 88064 | PE32 **x86** .NET DLL (Intel i386 Mono/.Net assembly). **Architecture mismatch risk** with x64 process (see §5) |
| `Assets/*.png` | 6 files | StoreLogo/Square44x44/Square150x150/Square310x310/Wide310x150/SmallTile present |

No `AppxSignature.p7x` / code-integrity catalog found in package — **package is unsigned**.

## 2. Manifest (as found in existing MSIX)

- **Identity:** `Name=Quadrest.App`, `Publisher=CN=Quadrest`, `Version=0.8.0.0`, `ProcessorArchitecture=x64`.
- **Display:** `DisplayName=QUADREST`, `PublisherDisplayName=Quadrest`.
- **Entry point:** `Application Id=QUADREST Executable=QUADREST.exe EntryPoint=Windows.FullTrustApplication` (full-trust desktop).
- **TargetDeviceFamily:** `Windows.Desktop`, Min `10.0.17763.0`, MaxTested `10.0.26100.0`.
- **Visual elements / logos:** all referenced assets exist in package.
- **Extensions:** `windows.startupTask` (QuadrestStartup, Enabled=false, Executable=QUADREST.exe); `windows.firewallRules` (inbound TCP, profile=private, Executable=QUADREST.exe).
- **Capabilities:** `runFullTrust` only.

## 3. Identity / Partner Center readiness

**BLOCKER (manual):** The package identity (`Quadrest.App` / `CN=Quadrest`) is a placeholder/test identity, not confirmed to match Microsoft Partner Center. 
For Store submission the MSIX Identity `Name`, `Publisher` (CN=...), and `PublisherDisplayName` **must exactly match** Partner Center → Product identity values for Store Product ID `w9crhx0eukzw` (recorded in `store/Package.appxmanifest` / `store/STORE_APP_ID.txt`). 
Do **not** guess or invent these values. The build scripts accept them as parameters/secrets.

## 4. Executable / dependency validation (static)

- **Shipping executable:** WPF app is the shipping UI (`QuadrestWpf.exe`, .NET Framework 4.8, x64). `QUADREST.exe` is a byte-identical copy used to satisfy manifest executable name — acceptable, but redundant.
- **Native dependency:** `QuadrestEngine.dll` (x64) matches WPF app architecture — OK.
- **Managed dependency:** `AdsJumboWinForm.dll` is **x86 (PE32 Intel i386, .NET)** while the app is **x64**. This is a likely runtime incompatibility (`BadImageFormatException`) when loading the ad control in an x64 process. The app catches exceptions around ad load (`TryShowAd` wraps `ShowBanner`), so core app should still run, but **ads are likely non-functional** in this package. Also needs Store/SDK policy confirmation (see Privacy & Advertising doc).
- **Runtime:** targets .NET Framework 4.8 (`supportedRuntime v4.0 .NETFramework,Version=v4.8`). Windows 10 17763+ includes .NET Framework 4.8 on supported builds, but this must be validated on target images.
- **Missing dependency check:** cannot run `dumpbin`/`Dependencies`/WACK on Linux; no Windows runtime launch test executed here.

## 5. Manifest / capability risks found

- **Firewall rule (removed in source manifest):** Existing package declares an inbound private TCP firewall rule for `QUADREST.exe`. The WPF app contains no phone-remote/listener code (remote server exists in Win32 app, not WPF). This is unnecessary and risky for Store review. Source `store/Package.appxmanifest` was fixed to remove the firewall extension; package must be rebuilt.
- **StartupTask:** declared but the app does not implement StartupTask registration API handling; may be benign (Enabled=false) but should be validated. Kept because it matches prior packaging; confirm it is needed.
- **runFullTrust:** required for this desktop app (process monitoring, hardware/optimizer). Keep.
- **No unnecessary restricted capabilities** beyond runFullTrust.

## 6. Signing

- Existing MSIX: **unsigned** (no signature). Correct for Microsoft Store ingestion (Store signs with Partner Center identity). Not installable for local sideloading without signing/trusted cert.
- No certificates/keys are embedded or generated.

## 7. Changes made in source (this pass)

- `store/Package.appxmanifest`: removed unnecessary `windows.firewallRules` extension (not used by WPF app).
- Added `store/VERIFY_MSIX.ps1`, `store/TEST_INSTALLATION.ps1`, `store/STORE_RELEASE.ps1`, updated `store/BUILD_MSIX_WPF.ps1`/docs.
- Added docs: audit/validation/submission/privacy/install/release notes.

## 8. External blockers (require user / Windows)

1. **Partner Center identity** (Name/Publisher/PublisherDisplayName) — required before Store submission.
2. **Windows validation** — MakeAppx/signing verify/WACK/install/runtime tests not run on Linux.
3. **AdsJumbo compatibility** — x86 DLL in x64 package; Store/desktop/MSIX/provider policy not confirmed by running on Windows.
4. **Code signing for local testing** — user must supply/test cert (not for Store upload).
