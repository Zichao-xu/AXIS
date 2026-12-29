# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# Installs the test-signed AXIS driver package next to this script and creates one root-enumerated
# "Axis" adapter (what devcon install does). Experimental: test-signing mode only (D010).
# Run as administrator: powershell -ExecutionPolicy Bypass -File install.ps1
$ErrorActionPreference = 'Stop'
$d = $PSScriptRoot
$opts = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control').SystemStartOptions
if ($opts -notmatch 'TESTSIGNING') {
    'Test signing is off. Turn it on and reboot, then run this again (it lowers the system''s driver checks):'
    '  bcdedit /set testsigning on'
    exit 1
}
# The catalog is signed by a test certificate the WDK made on the CI runner for this build (its
# private key did not outlive the build); Windows loads the driver only if that certificate is trusted.
$cert = (Get-AuthenticodeSignature "$d\axis.cat").SignerCertificate
foreach ($s in 'Root', 'TrustedPublisher') {
    $st = New-Object Security.Cryptography.X509Certificates.X509Store $s, 'LocalMachine'
    $st.Open('ReadWrite'); $st.Add($cert); $st.Close()
}
"cert trusted: $($cert.Subject) $($cert.Thumbprint)"
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class AxisDev {
  [StructLayout(LayoutKind.Sequential)] public struct SP_DEVINFO_DATA { public int cbSize; public Guid ClassGuid; public int DevInst; public IntPtr Reserved; }
  [DllImport("setupapi.dll", SetLastError=true)] static extern IntPtr SetupDiCreateDeviceInfoList(ref Guid g, IntPtr hwnd);
  [DllImport("setupapi.dll", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool SetupDiCreateDeviceInfoW(IntPtr set, string name, ref Guid g, string desc, IntPtr hwnd, int flags, ref SP_DEVINFO_DATA d);
  [DllImport("setupapi.dll", SetLastError=true)] static extern bool SetupDiSetDeviceRegistryPropertyW(IntPtr set, ref SP_DEVINFO_DATA d, int prop, byte[] buf, int size);
  [DllImport("setupapi.dll", SetLastError=true)] static extern bool SetupDiCallClassInstaller(int fn, IntPtr set, ref SP_DEVINFO_DATA d);
  [DllImport("setupapi.dll", SetLastError=true)] static extern bool SetupDiDestroyDeviceInfoList(IntPtr set);
  [DllImport("newdev.dll", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool UpdateDriverForPlugAndPlayDevicesW(IntPtr hwnd, string hwid, string inf, int flags, out bool reboot);
  public static string Install(string inf) {
    Guid net = new Guid("4D36E972-E325-11CE-BFC1-08002BE10318");
    IntPtr set = SetupDiCreateDeviceInfoList(ref net, IntPtr.Zero);
    var d = new SP_DEVINFO_DATA(); d.cbSize = Marshal.SizeOf(typeof(SP_DEVINFO_DATA));
    try {
      if (!SetupDiCreateDeviceInfoW(set, "Net", ref net, null, IntPtr.Zero, 1, ref d)) return "create failed " + Marshal.GetLastWin32Error();
      byte[] hw = System.Text.Encoding.Unicode.GetBytes("Axis\0\0");
      if (!SetupDiSetDeviceRegistryPropertyW(set, ref d, 1, hw, hw.Length)) return "hardware id failed " + Marshal.GetLastWin32Error();
      if (!SetupDiCallClassInstaller(0x19, set, ref d)) return "register failed " + Marshal.GetLastWin32Error();
      bool rb;
      if (!UpdateDriverForPlugAndPlayDevicesW(IntPtr.Zero, "Axis", inf, 1, out rb)) return "driver install failed " + Marshal.GetLastWin32Error();
      return "installed, reboot needed: " + rb;
    } finally { SetupDiDestroyDeviceInfoList(set); }
  }
}
'@
[AxisDev]::Install("$d\axis.inf")
Start-Sleep 3
Get-NetAdapter -InterfaceDescription 'AXIS*' | Format-Table -AutoSize Name, InterfaceDescription, Status | Out-String -Width 200
