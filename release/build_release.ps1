# Run from the "x64 Native Tools Command Prompt for VS" (PowerShell). Tests, builds, checksums.
$ErrorActionPreference = "Stop"; Set-Location (Join-Path $PSScriptRoot "..")
cmake -S . -B build\rel -A x64 -DQUADREST_ADS=ON; if ($LASTEXITCODE) { throw "configure failed" }
cmake --build build\rel --config Release; if ($LASTEXITCODE) { throw "build failed" }
ctest --test-dir build\rel -C Release --output-on-failure; if ($LASTEXITCODE) { throw "tests failed" }
New-Item -ItemType Directory -Force dist | Out-Null
Copy-Item build\rel\Release\quadrest.exe dist\QUADREST.exe -Force
(Get-FileHash dist\QUADREST.exe -Algorithm SHA256).Hash + "  QUADREST.exe" | Set-Content dist\SHA256SUMS.txt
