# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# Removes the AXIS adapter, the driver package and the test certificate install.ps1 trusted.
# Stop tunnel services first (axis /uninstalltunnelservice NAME). Run as administrator.
$ErrorActionPreference = 'Continue'
Get-PnpDevice -FriendlyName 'AXIS*' -ErrorAction SilentlyContinue | ForEach-Object { pnputil /remove-device $_.InstanceId | Out-Null }
$pub = (pnputil /enum-drivers | Out-String) -split "`r?`n`r?`n" | Where-Object { $_ -match 'axis\.inf' } |
    ForEach-Object { if ($_ -match '(oem\d+\.inf)') { $Matches[1] } }
foreach ($p in $pub) { pnputil /delete-driver $p /uninstall /force | Out-Null }
$cat = Join-Path $PSScriptRoot 'axis.cat'
if (Test-Path $cat) {
    $t = (Get-AuthenticodeSignature $cat).SignerCertificate.Thumbprint
    foreach ($s in 'Root', 'TrustedPublisher') { Remove-Item "Cert:\LocalMachine\$s\$t" -ErrorAction SilentlyContinue }
}
'AXIS driver removed. Test signing stays as it is (bcdedit /set testsigning off, then reboot, to turn it off).'
