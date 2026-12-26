# Local install/uninstall smoke test for QUADREST MSIX (Windows). Requires admin for Add-AppxPackage on some systems.
# Usage: .\TEST_INSTALLATION.ps1 -Msix ..\release\QUADREST-WPF_0.8.0.0_x64.msix
param([Parameter(Mandatory)]$Msix)
$ErrorActionPreference = "Stop"
$Msix = (Resolve-Path $Msix).Path
if (-not (Test-Path $Msix)) { throw "MSIX not found: $Msix" }

Write-Host "== Package =="
Get-Item $Msix | Select-Object Name,Length
(Get-FileHash $Msix -Algorithm SHA256).Hash

Write-Host "== Install =="
Add-AppxPackage -Path $Msix
Write-Host "Installed. Launching..."

$pkg = Get-AppxPackage | Where-Object { $_.Name -like "*Quadrest*" -or $_.PackageFullName -like "*Quadrest*" } | Sort-Object InstallLocation -Descending | Select-Object -First 1
if (-not $pkg) { throw "Installed package not found by name 'Quadrest'" }
$pkg | Format-List Name,PackageFullName,PackageFamilyName,InstallLocation,Status

# Launch via shell (uses manifest app id)
$family = $pkg.PackageFamilyName
try {
  Start-Process "shell:AppsFolder\$family!QUADREST"
  Write-Host "Launch command issued (shell:AppsFolder\$family!QUADREST). Verify UI manually."
} catch {
  Write-Warning "Could not launch via AppsFolder: $($_.Exception.Message)"
}

Write-Host ""
Write-Host "Manual checks to perform now:"
Write-Host " - App launches and shows Dashboard"
Write-Host " - Navigation pages open (Performance/Processes/Health/Optimizer/Storage/Network/Security/Software/Export/Settings)"
Write-Host " - Settings > Privacy Policy opens"
Write-Host " - Ad consent prompt behaves as expected; no crash when ad DLL missing/incompatible"
Write-Host " - Optimizer plan/restore flow works (no destructive actions without confirmation)"
Write-Host " - Close app cleanly"
Write-Host ""
Write-Host "When done, uninstall with:"
Write-Host "  Remove-AppxPackage -Package $($pkg.PackageFullName)"
