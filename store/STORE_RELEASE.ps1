# Build + package + verify QUADREST WPF MSIX for Microsoft Store (Windows).
# Usage:
#   .\STORE_RELEASE.ps1 -IdentityName "<PartnerCenterName>" -Publisher "CN=<PartnerCenterPublisher>" -PublisherDisplay "<Name>" -Version 0.8.0.0
# If identity params are omitted, uses placeholders (NOT Store-submittable).
param(
  $IdentityName = "Quadrest.App",
  $Publisher = "CN=Quadrest",
  $PublisherDisplay = "Quadrest",
  $Version = "1.0.0.0"
)
$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..")

if ($IdentityName -eq "Quadrest.App" -or $Publisher -eq "CN=Quadrest") {
  Write-Warning "Using placeholder identity. For Store submission pass exact Partner Center Identity/Publisher/PublisherDisplay values."
}

Write-Host "== Build native engine DLL =="
cmake -S $root -B (Join-Path $root "build/wpf") -G "Visual Studio 17 2022" -A x64
if ($LASTEXITCODE) { throw "cmake configure failed" }
cmake --build (Join-Path $root "build/wpf") --config Release --target QuadrestEngine
if ($LASTEXITCODE) { throw "native build failed" }
$dll = Get-ChildItem -Recurse (Join-Path $root "build/wpf") -Filter QuadrestEngine.dll | Select-Object -First 1
if (-not $dll) { throw "QuadrestEngine.dll not found" }
Copy-Item $dll.FullName (Join-Path $root "desktop_wpf/QuadrestEngine.dll") -Force

Write-Host "== Build WPF app =="
dotnet restore (Join-Path $root "desktop_wpf/Quadrest.csproj")
dotnet build (Join-Path $root "desktop_wpf/Quadrest.csproj") -c Release -o (Join-Path $root "dist/wpf") --no-restore
if ($LASTEXITCODE) { throw "dotnet build failed" }

Write-Host "== Package MSIX =="
& (Join-Path $PSScriptRoot "BUILD_MSIX_WPF.ps1") -WpfDir (Join-Path $root "dist/wpf") -IdentityName $IdentityName -Publisher $Publisher -PublisherDisplay $PublisherDisplay -Version $Version

Write-Host "== Verify =="
& (Join-Path $PSScriptRoot "VERIFY_MSIX.ps1") -Msix (Join-Path $root "dist/QUADREST-WPF_${Version}_x64.msix")

Write-Host "== SHA256 =="
(Get-FileHash (Join-Path $root "dist/QUADREST-WPF_${Version}_x64.msix") -Algorithm SHA256).Hash
