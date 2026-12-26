# MSIX publish (Microsoft Store) - ready

Store Product ID: `w9crhx0eukzw`  
Store link: https://www.microsoft.com/store/apps/w9crhx0eukzw

## GitHub Actions (recommended)
Workflow: `.github/workflows/wpf-msix.yml` ("wpf-msix")

It builds on `windows-latest`:
1. Builds native `QuadrestEngine.dll` (CMake/MSVC, from `desktop_wpf/engine_api.cpp`)
2. Builds the C# WPF app (`desktop_wpf/Quadrest.csproj`, .NET Framework 4.8)
3. Packs an unsigned MSIX with `makeappx.exe` using `store/Package.appxmanifest` + `store/Assets`
4. Uploads artifact `QUADREST-WPF-StoreReady` (contains `dist/wpf/` and the `.msix`)

### For real Store submission
Run the workflow manually (**Actions -> wpf-msix -> Run workflow**) and set these inputs to the **exact** values from Partner Center -> Product identity:

- `identity_name` = Identity / Name
- `publisher` = Identity / Publisher (the `CN=...` value)
- `publisher_display` = Publisher display name
- `version` = package version (`x.x.x.0`, must be higher than last submitted)

Or set repo secrets (used when inputs are empty): `STORE_IDENTITY_NAME`, `STORE_PUBLISHER`, `STORE_PUBLISHER_DISPLAY`.

The produced `.msix` is unsigned (correct for Store). Upload the `.msix` to Partner Center for Store ID `w9crhx0eukzw`; Microsoft Store signs it with the Partner Center identity.

## Local packaging (Windows)
```powershell
# from x64 Native Tools Command Prompt for VS
cmake -S . -B build/wpf -G "Visual Studio 17 2022" -A x64
cmake --build build/wpf --config Release --target QuadrestEngine
copy build\wpf\Release\QuadrestEngine.dll desktop_wpf\QuadrestEngine.dll
dotnet build desktop_wpf/Quadrest.csproj -c Release -o dist/wpf
powershell -ExecutionPolicy Bypass -File store/BUILD_MSIX_WPF.ps1 `
  -WpfDir dist/wpf -IdentityName "<PartnerCenterName>" -Publisher "CN=<PartnerCenterPublisher>" `
  -PublisherDisplay "<PublisherDisplayName>" -Version 0.8.0.0
```

## Notes
- The manifest is `store/Package.appxmanifest` (full-trust desktop app, `QUADREST.exe`).
- `desktop_wpf/QuadrestEngine.dll` is a build output (gitignored); CI/source builds it.
- Test locally before submitting: `Add-AppxPackage .\QUADREST-WPF_0.8.0.0_x64.msix`
