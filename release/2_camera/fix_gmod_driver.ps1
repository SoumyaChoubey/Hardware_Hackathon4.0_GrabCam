# Install the Silicon Labs CP210x driver on the GMOD (CP2102N that reports VeriFone VID_11CA & PID_0204).
# Does what Device Manager's "Have Disk" does. Needs administrator rights (Windows asks once).
$self = $MyInvocation.MyCommand.Path
$dir  = Split-Path -Parent $self
$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Start-Process powershell.exe -Verb RunAs -ArgumentList ('-NoProfile -ExecutionPolicy Bypass -File "' + $self + '"')
    exit
}
Start-Transcript -Path (Join-Path $dir 'fix_gmod_log.txt') -Force | Out-Null
Write-Host ""
Write-Host "  GMOD DRIVER FIX (CP2102N)" -ForegroundColor Cyan
try {
    $inf = @((Join-Path $dir 'CP210x_driver\silabser.inf'), "$env:USERPROFILE\esp\CP210x_driver\silabser.inf") | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $inf) {
        $zip = Get-ChildItem "$env:USERPROFILE\Downloads\CP210x_Universal_Windows_Driver*.zip" -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 1
        if ($zip) { $dest = Join-Path $dir 'CP210x_driver'; Expand-Archive -Path $zip.FullName -DestinationPath $dest -Force; $inf = Join-Path $dest 'silabser.inf' }
    }
    if (-not $inf -or -not (Test-Path $inf)) { throw "silabser.inf not found (expected in esp\CP210x_driver)" }
    Write-Host ("  driver file: " + $inf)
    Write-Host "  adding the driver to Windows..."
    pnputil /add-driver "$inf" | Out-Host
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;

public static class GmodFix
{
    [StructLayout(LayoutKind.Sequential)]
    public struct SP_DEVINFO_DATA { public uint cbSize; public Guid ClassGuid; public uint DevInst; public IntPtr Reserved; }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct SP_DEVINSTALL_PARAMS
    {
        public uint cbSize; public uint Flags; public uint FlagsEx; public IntPtr hwndParent;
        public IntPtr InstallMsgHandler; public IntPtr InstallMsgHandlerContext; public IntPtr FileQueue;
        public UIntPtr ClassInstallReserved; public uint Reserved;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)] public string DriverPath;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct SP_DRVINFO_DATA
    {
        public uint cbSize; public uint DriverType; public UIntPtr Reserved;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string Description;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string MfgName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string ProviderName;
        public uint DateLow; public uint DateHigh; public ulong DriverVersion;
    }

    const uint DIGCF_PRESENT = 0x2, DIGCF_ALLCLASSES = 0x4;
    const uint DI_ENUMSINGLEINF = 0x00010000;
    const uint DI_FLAGSEX_ALLOWEXCLUDEDDRVS = 0x00000800;
    const uint SPDIT_CLASSDRIVER = 1, SPDIT_COMPATDRIVER = 2;

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr SetupDiGetClassDevsW(IntPtr classGuid, string enumerator, IntPtr hwnd, uint flags);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiEnumDeviceInfo(IntPtr set, uint index, ref SP_DEVINFO_DATA data);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiGetDeviceInstanceIdW(IntPtr set, ref SP_DEVINFO_DATA data, StringBuilder id, int size, out int required);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiGetDeviceInstallParamsW(IntPtr set, ref SP_DEVINFO_DATA data, ref SP_DEVINSTALL_PARAMS p);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiSetDeviceInstallParamsW(IntPtr set, ref SP_DEVINFO_DATA data, ref SP_DEVINSTALL_PARAMS p);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiBuildDriverInfoList(IntPtr set, ref SP_DEVINFO_DATA data, uint type);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiEnumDriverInfoW(IntPtr set, ref SP_DEVINFO_DATA data, uint type, uint index, ref SP_DRVINFO_DATA drv);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiSetSelectedDriverW(IntPtr set, ref SP_DEVINFO_DATA data, ref SP_DRVINFO_DATA drv);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiDestroyDeviceInfoList(IntPtr set);
    [DllImport("newdev.dll", SetLastError = true)]
    static extern bool DiInstallDevice(IntPtr hwnd, IntPtr set, ref SP_DEVINFO_DATA data, ref SP_DRVINFO_DATA drv, uint flags, out bool reboot);

    static string Err(string what) { return what + " failed, Windows error 0x" + Marshal.GetLastWin32Error().ToString("X"); }

    /* Install the driver in 'inf' on the present USB device whose instance ID starts with idPrefix,
       choosing the model whose description contains 'want' — what Device Manager's "Have Disk" does. */
    public static string Install(string idPrefix, string inf, string want)
    {
        IntPtr set = SetupDiGetClassDevsW(IntPtr.Zero, "USB", IntPtr.Zero, DIGCF_PRESENT | DIGCF_ALLCLASSES);
        if (set == new IntPtr(-1)) return Err("listing USB devices");
        try
        {
            for (uint i = 0; ; i++)
            {
                var dev = new SP_DEVINFO_DATA(); dev.cbSize = (uint)Marshal.SizeOf(typeof(SP_DEVINFO_DATA));
                if (!SetupDiEnumDeviceInfo(set, i, ref dev)) break;
                var sb = new StringBuilder(512); int req;
                if (!SetupDiGetDeviceInstanceIdW(set, ref dev, sb, sb.Capacity, out req)) continue;
                string id = sb.ToString();
                if (!id.StartsWith(idPrefix, StringComparison.OrdinalIgnoreCase)) continue;

                var p = new SP_DEVINSTALL_PARAMS(); p.cbSize = (uint)Marshal.SizeOf(typeof(SP_DEVINSTALL_PARAMS));
                if (!SetupDiGetDeviceInstallParamsW(set, ref dev, ref p)) return Err("reading install settings");
                p.Flags |= DI_ENUMSINGLEINF; p.FlagsEx |= DI_FLAGSEX_ALLOWEXCLUDEDDRVS; p.DriverPath = inf;
                if (!SetupDiSetDeviceInstallParamsW(set, ref dev, ref p)) return Err("pointing at the driver file");

                foreach (uint type in new uint[] { SPDIT_CLASSDRIVER, SPDIT_COMPATDRIVER })
                {
                    if (!SetupDiBuildDriverInfoList(set, ref dev, type)) continue;
                    var found = new StringBuilder();
                    for (uint k = 0; ; k++)
                    {
                        var drv = new SP_DRVINFO_DATA(); drv.cbSize = (uint)Marshal.SizeOf(typeof(SP_DRVINFO_DATA));
                        if (!SetupDiEnumDriverInfoW(set, ref dev, type, k, ref drv)) break;
                        found.Append(" [" + drv.Description + "]");
                        if (drv.Description == null || drv.Description.IndexOf(want, StringComparison.OrdinalIgnoreCase) < 0) continue;
                        if (!SetupDiSetSelectedDriverW(set, ref dev, ref drv)) return Err("selecting " + drv.Description);
                        bool reboot;
                        if (!DiInstallDevice(IntPtr.Zero, set, ref dev, ref drv, 0, out reboot)) return Err("installing " + drv.Description + " on " + id);
                        return "INSTALLED: " + drv.Description + " on " + id + (reboot ? " (Windows wants a restart)" : "");
                    }
                    if (found.Length > 0) return "no '" + want + "' model in the driver file; it has:" + found;
                }
                return "the driver file offered no drivers for " + id;
            }
            return "NOT_FOUND: no device " + idPrefix + " is plugged in";
        }
        finally { SetupDiDestroyDeviceInfoList(set); }
    }

    public static string Sizes()
    {
        return "SP_DEVINFO_DATA " + Marshal.SizeOf(typeof(SP_DEVINFO_DATA)) + ", SP_DEVINSTALL_PARAMS " + Marshal.SizeOf(typeof(SP_DEVINSTALL_PARAMS))
             + ", SP_DRVINFO_DATA " + Marshal.SizeOf(typeof(SP_DRVINFO_DATA)) + " (x64 Windows needs 32, 584, 1568)";
    }
}

'@
    Write-Host ("  " + [GmodFix]::Sizes())
    $r = [GmodFix]::Install('USB\VID_11CA&PID_0204', $inf, 'CP210x')
    if ($r -like 'INSTALLED*') { Write-Host ("  RESULT: " + $r) -ForegroundColor Green } else { Write-Host ("  RESULT: " + $r) -ForegroundColor Red }
} catch {
    Write-Host ("  RESULT: ERROR " + $_) -ForegroundColor Red
}
Start-Sleep -Seconds 3
Get-CimInstance Win32_PnPEntity | Where-Object { $_.PNPDeviceID -match 'VID_11CA' } | ForEach-Object { Write-Host ("  GMOD now: " + $_.Name + "  (error " + $_.ConfigManagerErrorCode + ")") }
Get-CimInstance Win32_PnPEntity | Where-Object { $_.Name -match '\(COM\d+\)' -and $_.PNPDeviceID -notmatch '^BTHENUM' } | ForEach-Object { Write-Host ("  PORT: " + $_.Name) -ForegroundColor Green }
Stop-Transcript | Out-Null
Write-Host ""
Read-Host "  press Enter to close"
