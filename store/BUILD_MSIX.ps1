# Usage: .\BUILD_MSIX.ps1 -Exe ..\build\quadrest.exe -IdentityName X -Publisher "CN=..." -PublisherDisplay Y
param([Parameter(Mandatory)]$Exe, [Parameter(Mandatory)]$IdentityName, [Parameter(Mandatory)]$Publisher,
      [Parameter(Mandatory)]$PublisherDisplay, $Version = "0.8.0.0")
$ErrorActionPreference = "Stop"
$mk = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\makeappx.exe" | Sort-Object FullName | Select-Object -Last 1
if (-not $mk) { throw "makeappx.exe not found: install the Windows SDK" }
$stage = Join-Path $PSScriptRoot "stage"; $out = Join-Path $PSScriptRoot "..\dist"
Remove-Item $stage -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $stage, $out | Out-Null
Copy-Item $Exe "$stage\QUADREST.exe"
Copy-Item "$PSScriptRoot\Assets" $stage -Recurse
$x = Get-Content "$PSScriptRoot\Package.appxmanifest" -Raw
$x = $x.Replace("__IDENTITY_NAME__", $IdentityName).Replace("__PUBLISHER__", $Publisher).Replace("__PUBLISHER_DISPLAY__", $PublisherDisplay).Replace("__VERSION__", $Version)
Set-Content "$stage\AppxManifest.xml" $x -Encoding UTF8
& $mk.FullName pack /o /d $stage /p "$out\QUADREST_${Version}_x64.msix"
if ($LASTEXITCODE) { throw "makeappx failed" }
