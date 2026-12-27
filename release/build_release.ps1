# Run from the "x64 Native Tools Command Prompt for VS" (PowerShell). Builds, tests, checksums.
$ErrorActionPreference = "Stop"; Set-Location (Join-Path $PSScriptRoot "..")
cmake -S . -B build\rel -A x64 -DQUADREST_ADS=ON -DQUADREST_BUILD_WPF_DLL=OFF
if ($LASTEXITCODE) { throw "configure failed" }

# Build the shipping EXE first (publish artifact).
cmake --build build\rel --config Release --target quadrest
if ($LASTEXITCODE) { throw "build failed" }

New-Item -ItemType Directory -Force dist | Out-Null
Copy-Item build\rel\Release\quadrest.exe dist\QUADREST.exe -Force
(Get-FileHash dist\QUADREST.exe -Algorithm SHA256).Hash + "  QUADREST.exe" | Set-Content dist\SHA256SUMS.txt

# Build and run tests (non-blocking for packaging; failures are reported).
cmake --build build\rel --config Release
if ($LASTEXITCODE) { Write-Warning "test build failed (shipping EXE was built)" }
else {
  ctest --test-dir build\rel -C Release --output-on-failure
  if ($LASTEXITCODE) { Write-Warning "tests failed (shipping EXE was built)" }
}
