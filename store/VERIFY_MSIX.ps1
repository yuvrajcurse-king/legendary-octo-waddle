# Verify QUADREST MSIX structure/identity/assets (Windows).
# Usage: .\VERIFY_MSIX.ps1 -Msix ..\release\QUADREST-WPF_0.8.0.0_x64.msix
param([Parameter(Mandatory)]$Msix)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Msix)) { throw "MSIX not found: $Msix" }

$mk = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\makeappx.exe" -ErrorAction SilentlyContinue | Sort-Object FullName -Desc | Select-Object -First 1
$sig = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue | Sort-Object FullName -Desc | Select-Object -First 1

Write-Host "== File =="; Get-Item $Msix | Select-Object Name,Length,LastWriteTime
Write-Host "== SHA256 =="; (Get-FileHash $Msix -Algorithm SHA256).Hash

$tmp = Join-Path $env:TEMP ("quadrest_msix_verify_" + [guid]::NewGuid())
New-Item -ItemType Directory -Force $tmp | Out-Null
try {
  Add-Type -AssemblyName System.IO.Compression.FileSystem
  [IO.Compression.ZipFile]::ExtractToDirectory((Resolve-Path $Msix), $tmp)

  $required = @("AppxManifest.xml","AppxBlockMap.xml","[Content_Types].xml","QUADREST.exe","QuadrestWpf.exe","QuadrestEngine.dll","Assets/StoreLogo.png","Assets/Square44x44Logo.png","Assets/Square150x150Logo.png","Assets/Square310x310Logo.png","Assets/Wide310x150Logo.png","Assets/SmallTile.png")
  foreach ($r in $required) { if (-not (Test-Path (Join-Path $tmp $r))) { throw "Missing required package file: $r" } }
  Write-Host "== Required files: OK =="

  [xml]$m = Get-Content (Join-Path $tmp "AppxManifest.xml")
  $id = $m.Package.Identity
  Write-Host "== Identity =="; $id | Format-List Name,Publisher,Version,ProcessorArchitecture
  if ($id.Name -eq '__IDENTITY_NAME__' -or $id.Publisher -eq '__PUBLISHER__') { throw "Manifest contains placeholder identity" }
  if ($id.Publisher -notlike 'CN=*') { Write-Warning "Publisher does not look like Partner Center CN=... value: $($id.Publisher)" }
  if ($id.ProcessorArchitecture -ne 'x64') { throw "Unexpected architecture: $($id.ProcessorArchitecture)" }

  $app = $m.Package.Applications.Application
  Write-Host "== Application =="; $app | Format-List Id,Executable,EntryPoint
  if (-not (Test-Path (Join-Path $tmp $app.Executable))) { throw "Manifest executable missing: $($app.Executable)" }

  Write-Host "== PE headers =="
  foreach ($exe in @("QUADREST.exe","QuadrestWpf.exe","QuadrestEngine.dll","AdsJumboWinForm.dll")) {
    $p = Join-Path $tmp $exe
    if (Test-Path $p) {
      $bytes = [IO.File]::ReadAllBytes($p)
      $pe = [BitConverter]::ToInt32($bytes, 0x3C)
      $machine = [BitConverter]::ToUInt16($bytes, $pe + 4)
      $arch = switch ($machine) { 0x8664 {"x64"} 0x14c {"x86"} 0xAA64 {"arm64"} default {"0x{0:x}" -f $machine} }
      Write-Host " $exe : $arch"
    }
  }

  if ($mk) {
    Write-Host "== makeappx verify (if supported) =="
    & $mk.FullName verify /p (Resolve-Path $Msix)
    if ($LASTEXITCODE) { Write-Warning "makeappx verify returned exit code $LASTEXITCODE (some SDK versions don't support verify for all packages)" }
  } else { Write-Warning "makeappx.exe not found; skipped pack-level verification" }

  if ($sig) {
    Write-Host "== signtool verify =="
    & $sig.FullName verify /pa /v (Resolve-Path $Msix)
    if ($LASTEXITCODE) { Write-Warning "Signature verification failed or package unsigned (expected for Store-ingestion package before Store signing)" }
  } else { Write-Warning "signtool.exe not found; skipped signature verification" }

  Write-Host "== Verification complete =="
} finally {
  Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
}
