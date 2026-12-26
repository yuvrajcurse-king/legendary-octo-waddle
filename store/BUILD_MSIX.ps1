# QUADREST MSIX build entrypoint (WPF/Store package).
# For the real Store submission identity, pass Partner Center values.
# Usage:
#   .\BUILD_MSIX.ps1 -IdentityName "<PartnerCenterName>" -Publisher "CN=<PartnerCenterPublisher>" -PublisherDisplay "<Name>" -Version 0.8.0.0
param(
  $IdentityName = "Quadrest.App",
  $Publisher = "CN=Quadrest",
  $PublisherDisplay = "Quadrest",
  $Version = "0.8.0.0"
)
$ErrorActionPreference = "Stop"
& (Join-Path $PSScriptRoot "STORE_RELEASE.ps1") -IdentityName $IdentityName -Publisher $Publisher -PublisherDisplay $PublisherDisplay -Version $Version
