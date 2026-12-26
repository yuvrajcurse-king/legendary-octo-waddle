# Release Notes — QUADREST WPF 0.8.0.0 (MSIX)

## Package
- `release/QUADREST-WPF_0.8.0.0_x64.msix` (unsigned, Store-ingestion-ready layout)

## Changes in this pass
- Audited existing MSIX (`QUADREST-WPF_0.8.0.0_x64.msix`).
- Added in-app Privacy Policy window (Settings > Privacy Policy).
- Removed unnecessary `windows.firewallRules` extension from `store/Package.appxmanifest` (WPF app has no listener/remote server).
- Added MSIX build/verify/test scripts: `store/BUILD_MSIX_WPF.ps1`, `store/VERIFY_MSIX.ps1`, `store/TEST_INSTALLATION.ps1`, `store/STORE_RELEASE.ps1`.
- Added GitHub Actions workflow `.github/workflows/wpf-msix.yml` to build native DLL + WPF + MSIX on Windows.
- Added audit/validation/submission/privacy/install docs.

## Known blockers / risks
- Partner Center identity values are placeholders (`Quadrest.App` / `CN=Quadrest`) — must be replaced with exact Partner Center values before Store submission.
- `AdsJumboWinForm.dll` in package is x86 while app is x64 — ad loading may fail; needs Windows runtime validation and provider/Store compatibility confirmation.
- WACK/install/runtime not executed in this Linux environment.
- Package is unsigned (expected for Store ingestion). Local sideload requires signing.

## Not changed
- No app features removed.
- No branding/version history rewritten.
- No fake certificate/signature/identity.
