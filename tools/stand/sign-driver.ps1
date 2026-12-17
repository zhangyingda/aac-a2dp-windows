<#
.SYNOPSIS
  Test-signs the AacA2dp driver package with a self-signed certificate.

.DESCRIPTION
  Run on the development machine after build_driver.cmd. Creates (once) a
  code-signing certificate "CN=AacA2dp Test" in CurrentUser\My, exports its
  public part to AacA2dpTest.cer next to the package, and signs AacA2dp.sys
  and aaca2dp.cat with SHA-256.

  The certificate is trusted by the installer that imports it. Nothing here
  changes boot options or installs drivers.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools\stand\sign-driver.ps1 -Configuration Release
#>
param(
    [ValidateSet('Debug', 'Release')] [string] $Configuration = 'Debug'
)
$ErrorActionPreference = 'Stop'

$root = Resolve-Path "$PSScriptRoot\..\.."
$package = Join-Path $root "build\AacA2dp\$Configuration\AacA2dp"
# the newest Windows SDK's signtool
$signtool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\10.*\x64\signtool.exe" -ErrorAction SilentlyContinue |
    Sort-Object { [version]$_.Directory.Parent.Name } -Descending | Select-Object -First 1 -ExpandProperty FullName
$subject = 'CN=AacA2dp Test'

if (-not (Test-Path "$package\AacA2dp.sys")) { throw "No package at ${package}: run build_driver.cmd $Configuration first." }
if (-not $signtool) { throw 'signtool not found: install the Windows SDK' }

$cert = Get-ChildItem Cert:\CurrentUser\My | Where-Object { $_.Subject -eq $subject -and $_.HasPrivateKey } |
    Sort-Object NotAfter -Descending | Select-Object -First 1
if (-not $cert) {
    Write-Host "Creating test certificate '$subject' in CurrentUser\My"
    $cert = New-SelfSignedCertificate -Subject $subject -Type CodeSigningCert -KeyAlgorithm RSA -KeyLength 3072 `
        -HashAlgorithm SHA256 -CertStoreLocation Cert:\CurrentUser\My -NotAfter (Get-Date).AddYears(3)
}
Export-Certificate -Cert $cert -FilePath "$package\AacA2dpTest.cer" | Out-Null

# The catalog covers the .sys and .inf, so sign the binary first, then the catalog.
foreach ($file in "$package\AacA2dp.sys", "$package\aaca2dp.cat") {
    & $signtool sign /fd SHA256 /sha1 $cert.Thumbprint /s My /v $file
    if ($LASTEXITCODE -ne 0) { throw "signtool failed for $file" }
}
Write-Host "Signed package: $package (certificate thumbprint $($cert.Thumbprint))"
