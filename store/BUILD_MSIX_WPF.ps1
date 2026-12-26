# Build a Store-ready (unsigned) MSIX for the WPF app.
# Usage:
#   .\BUILD_MSIX_WPF.ps1 -WpfDir ..\dist\wpf -IdentityName "X" -Publisher "CN=..." -PublisherDisplay "Y" -Version 0.8.0.0
# Run on Windows (needs Windows SDK / makeappx.exe). For Store submission, use the EXACT
# Identity/Publisher values from Partner Center (Product identity). The Store signs the package.
param(
  [Parameter(Mandatory)]$WpfDir,
  [Parameter(Mandatory)]$IdentityName,
  [Parameter(Mandatory)]$Publisher,
  [Parameter(Mandatory)]$PublisherDisplay,
  $Version = "0.8.0.0"
)
$ErrorActionPreference = "Stop"
$mk = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\makeappx.exe" | Sort-Object FullName -Desc | Select-Object -First 1
if (-not $mk) { throw "makeappx.exe not found: install the Windows SDK" }

$stage = Join-Path $PSScriptRoot "stage-wpf"
$out = Join-Path $PSScriptRoot "..\dist"
Remove-Item $stage -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $stage, $out | Out-Null

Copy-Item (Join-Path $WpfDir "*") $stage -Recurse -Force
if (-not (Test-Path "$stage\QuadrestWpf.exe")) { throw "QuadrestWpf.exe not found in $WpfDir" }
Copy-Item "$stage\QuadrestWpf.exe" "$stage\QUADREST.exe" -Force
if (Test-Path "$stage\QuadrestWpf.exe.config") { Copy-Item "$stage\QuadrestWpf.exe.config" "$stage\QUADREST.exe.config" -Force }
Remove-Item "$stage\QuadrestWpf.exe","$stage\QuadrestWpf.pdb" -Force -ErrorAction SilentlyContinue
Copy-Item "$PSScriptRoot\Assets" $stage -Recurse -Force

$x = Get-Content "$PSScriptRoot\Package.appxmanifest" -Raw
$x = $x.Replace("__IDENTITY_NAME__", $IdentityName).Replace("__PUBLISHER__", $Publisher).Replace("__PUBLISHER_DISPLAY__", $PublisherDisplay).Replace("__VERSION__", $Version)
Set-Content "$stage\AppxManifest.xml" $x -Encoding UTF8

$pkg = "$out\QUADREST-WPF_${Version}_x64.msix"
& $mk.FullName pack /o /d $stage /p $pkg
if ($LASTEXITCODE) { throw "makeappx failed" }
Write-Host "Created $pkg"
