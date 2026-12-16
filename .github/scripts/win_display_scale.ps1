# Set the primary display of a Windows CI runner to a resolution and a display scale (DPI),
# for the HiDPI layout test (docs/testing.md "HiDPI displays").
#
#   pwsh .github/scripts/win_display_scale.ps1 -Width 1920 -Height 1080 -Percent 150
#
# The resolution goes through ChangeDisplaySettingsEx; the scale through the display
# configuration API (DisplayConfigGetDeviceInfo / DisplayConfigSetDeviceInfo with the source
# DPI scale requests, the same calls the Settings app makes), which applies at once, without
# signing out, to every process started afterwards. Windows offers only the scales a
# resolution allows (Settings > Display > Scale), so the script prints the modes and the
# scale range it finds and fails, saying why, when the asked scale is out of reach. It never
# pretends: the test that follows reads the scale back from the app's own window.
#
# On GitHub's windows-latest runners (December 2026) the display starts at 1024 x 768
# (100 to 125 %) and offers modes up to 1920 x 1080 (100 to 175 %); larger modes are
# refused (DISP_CHANGE_BADMODE), so 200 % is out of reach there.
param(
    [int]$Width = 0,
    [int]$Height = 0,
    [Parameter(Mandatory = $true)][int]$Percent
)
$ErrorActionPreference = 'Stop'

Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

public static class HemDisplay {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct DEVMODE {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmDeviceName;
        public short dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra;
        public int dmFields, dmPositionX, dmPositionY, dmDisplayOrientation, dmDisplayFixedOutput;
        public short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmFormName;
        public short dmLogPixels;
        public int dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency;
        public int dmICMMethod, dmICMIntent, dmMediaType, dmDitherType, dmReserved1, dmReserved2;
        public int dmPanningWidth, dmPanningHeight;
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern bool EnumDisplaySettingsW(string device, int mode, ref DEVMODE dm);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern int ChangeDisplaySettingsExW(string device, ref DEVMODE dm, IntPtr hwnd,
                                               int flags, IntPtr param);
    [DllImport("user32.dll")]
    static extern int GetDisplayConfigBufferSizes(uint flags, out uint paths, out uint modes);
    [DllImport("user32.dll")]
    static extern int QueryDisplayConfig(uint flags, ref uint npaths, byte[] paths,
                                         ref uint nmodes, byte[] modes, IntPtr topology);
    [DllImport("user32.dll")]
    static extern int DisplayConfigGetDeviceInfo(byte[] packet);
    [DllImport("user32.dll")]
    static extern int DisplayConfigSetDeviceInfo(byte[] packet);

    const int ENUM_CURRENT_SETTINGS = -1;
    const int DM_PELSWIDTH = 0x80000, DM_PELSHEIGHT = 0x100000;
    const int CDS_UPDATEREGISTRY = 1;
    const uint QDC_ONLY_ACTIVE_PATHS = 2;
    const int PATH_SIZE = 72, MODE_SIZE = 64;
    const int GET_DPI_SCALE = -3, SET_DPI_SCALE = -4;
    // the scale steps of the display configuration API, in percent
    public static readonly int[] Steps = {100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500};

    public static string Modes() {
        var seen = new SortedSet<string>();
        var dm = new DEVMODE();
        dm.dmSize = (short)Marshal.SizeOf(typeof(DEVMODE));
        for (int i = 0; EnumDisplaySettingsW(null, i, ref dm); ++i) {
            seen.Add(dm.dmPelsWidth.ToString("D5") + "x" + dm.dmPelsHeight);
        }
        var list = new List<string>();
        foreach (var s in seen) list.Add(s.TrimStart('0'));
        return string.Join(" ", list);
    }

    public static string Current() {
        var dm = new DEVMODE();
        dm.dmSize = (short)Marshal.SizeOf(typeof(DEVMODE));
        EnumDisplaySettingsW(null, ENUM_CURRENT_SETTINGS, ref dm);
        return dm.dmPelsWidth + "x" + dm.dmPelsHeight;
    }

    public static int SetResolution(int w, int h) {
        var dm = new DEVMODE();
        dm.dmSize = (short)Marshal.SizeOf(typeof(DEVMODE));
        EnumDisplaySettingsW(null, ENUM_CURRENT_SETTINGS, ref dm);
        dm.dmPelsWidth = w;
        dm.dmPelsHeight = h;
        dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
        return ChangeDisplaySettingsExW(null, ref dm, IntPtr.Zero, CDS_UPDATEREGISTRY, IntPtr.Zero);
    }

    // The first active path's source: its adapter LUID (8 bytes) and source id.
    static byte[] Header(int type, int size) {
        uint np, nm;
        int rc = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, out np, out nm);
        if (rc != 0 || np == 0) throw new Exception("GetDisplayConfigBufferSizes: " + rc);
        var paths = new byte[np * PATH_SIZE];
        var modes = new byte[nm * MODE_SIZE];
        rc = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, ref np, paths, ref nm, modes, IntPtr.Zero);
        if (rc != 0) throw new Exception("QueryDisplayConfig: " + rc);
        var p = new byte[size];
        BitConverter.GetBytes(type).CopyTo(p, 0);
        BitConverter.GetBytes(size).CopyTo(p, 4);
        Array.Copy(paths, 0, p, 8, 8);   // sourceInfo.adapterId
        Array.Copy(paths, 8, p, 16, 4);  // sourceInfo.id
        return p;
    }

    // {min, current, max} as percentages
    public static int[] Range() {
        var p = Header(GET_DPI_SCALE, 32);
        int rc = DisplayConfigGetDeviceInfo(p);
        if (rc != 0) throw new Exception("DisplayConfigGetDeviceInfo: " + rc);
        int min = BitConverter.ToInt32(p, 20), cur = BitConverter.ToInt32(p, 24),
            max = BitConverter.ToInt32(p, 28);
        int rec = -min; // the recommended step is relative 0
        return new int[] {Steps[rec + min], Steps[rec + cur], Steps[Math.Min(rec + max, Steps.Length - 1)]};
    }

    public static int SetPercent(int pct) {
        var g = Header(GET_DPI_SCALE, 32);
        int rc = DisplayConfigGetDeviceInfo(g);
        if (rc != 0) throw new Exception("DisplayConfigGetDeviceInfo: " + rc);
        int min = BitConverter.ToInt32(g, 20);
        int idx = Array.IndexOf(Steps, pct);
        if (idx < 0) throw new Exception(pct + " % is not a Windows scale step");
        var p = Header(SET_DPI_SCALE, 24);
        BitConverter.GetBytes(idx + min).CopyTo(p, 20); // relative to the recommended step
        return DisplayConfigSetDeviceInfo(p);
    }
}
'@

Write-Host "display modes: $([HemDisplay]::Modes())"
Write-Host "current resolution: $([HemDisplay]::Current())"
if ($Width -gt 0 -and $Height -gt 0) {
    $rc = [HemDisplay]::SetResolution($Width, $Height)
    Write-Host "set resolution ${Width}x${Height}: ChangeDisplaySettingsEx returned $rc"
    Write-Host "current resolution: $([HemDisplay]::Current())"
}
$r = [HemDisplay]::Range()
Write-Host "display scale: $($r[1]) % (this resolution allows $($r[0]) to $($r[2]) %)"
if ($Percent -lt $r[0] -or $Percent -gt $r[2]) {
    Write-Host "::error::$Percent % is outside the scales Windows allows at $([HemDisplay]::Current()) ($($r[0]) to $($r[2]) %)"
    exit 1
}
$rc = [HemDisplay]::SetPercent($Percent)
$r = [HemDisplay]::Range()
Write-Host "set $Percent %: DisplayConfigSetDeviceInfo returned $rc; display scale now $($r[1]) %"
if ($rc -ne 0 -or $r[1] -ne $Percent) {
    Write-Host "::error::the display scale did not change to $Percent %"
    exit 1
}
