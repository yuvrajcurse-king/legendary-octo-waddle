# Microsoft Store packaging (QUADREST)

**Store Product ID (Store ID):** `w9crhx0eukzw`  
**Store listing link:** https://www.microsoft.com/store/apps/w9crhx0eukzw  
**Protocol link:** `ms-windows-store://pdp/?ProductId=w9crhx0eukzw`

## What this folder contains
- `Package.appxmanifest` — MSIX manifest (edit Identity before packaging; see below).
- `Assets/` — Store logo tiles generated from `icon/pc.png`.
- `STORE_APP_ID.txt` — the Store Product ID.

## Important: confirm the Partner Center identity
The Store Product ID above identifies the listing. The MSIX **Package Identity** (`Name`, `Publisher`, `PublisherDisplayName`) must match the values shown in
Partner Center → your app → Product identity **exactly** (the Publisher is the `CN=...` certificate subject assigned by Partner Center).
Before building the package, open `Package.appxmanifest` and replace:
- `Identity Name="..."` 
- `Identity Publisher="CN=..."` 
- `PublisherDisplayName`
- `DisplayName` (if your reserved name differs)

## Build the EXE (already cross-compiled on Linux in this repo)
```bash
bash scripts/release.sh --demo   # or a real signed release (needs QUADREST_PFX)
# output: build/QUADREST.exe and dist/QUADREST-Setup-0.8.0*.exe
```

## Package as MSIX (run on Windows)
1. Install Windows SDK (for `makeappx.exe` / `signtool.exe`) or use Visual Studio.
2. Copy the release exe into a clean packaging folder:
   ```powershell
   mkdir msix-layout
   copy ..\build\QUADREST.exe msix-layout\
   copy Package.appxmanifest msix-layout\
   xcopy /E /I Assets msix-layout\Assets
   ```
3. Create the package:
   ```powershell
   & "C:\Program Files (x86)\Windows Kits\10\bin\<SDKVER>\x64\makeappx.exe" pack /d msix-layout /p dist\QUADREST_0.8.0.0_x64.msix /o
   ```
4. For local testing only, sign with a test cert (Store will re-sign on submission):
   ```powershell
   signtool sign /fd SHA256 /a /f testcert.pfx /p <password> dist\QUADREST_0.8.0.0_x64.msix
   ```
5. For Microsoft Store submission, upload the `.msix` / `.msixupload` through Partner Center for the app with Store ID `w9crhx0eukzw`.
   The Store signs the package with the Microsoft-trusted certificate that matches your Partner Center identity.

## Notes
- This is a Win32 desktop app packaged as a full-trust MSIX (`runFullTrust`).
- The EXE built by `scripts/release.sh` is the native Win32/Win64 app (`build/QUADREST.exe`).
- `desktop_wpf/` contains an older WPF shell prototype; the shipping app is the native Win32 build.
- Test the MSIX locally with `Add-AppxPackage .\QUADREST_0.8.0.0_x64.msix` before submitting.
