# Starts BloodLX with settings of its own and takes the steps, one after another with ";" between them:
#   wait:SECONDS   idle:MS (stops here when somebody used the computer within that time)   size:W,H
#   inv:NAME (presses the control a screen reader calls so)   key:VIRTUAL-KEY   click:X,Y   rclick:X,Y   move:X,Y (in % of the window)
#   shot:NAME (a picture of the window, Out-NAME.png)   uia:N (the first N things a screen reader finds)   info
# The steps are messages to the window: the mouse and the keyboard of the computer are left alone.
param([string]$Exe, [string]$App, [string]$Out, [string]$Steps)
[Console]::OutputEncoding = [Text.Encoding]::UTF8
Add-Type -AssemblyName System.Drawing, UIAutomationClient, UIAutomationTypes
Add-Type @"
using System; using System.Text; using System.Runtime.InteropServices;
public class S {
public delegate bool P(IntPtr h, IntPtr l);
[StructLayout(LayoutKind.Sequential)] public struct R { public int l, t, r, b; }
[StructLayout(LayoutKind.Sequential)] public struct L { public uint n, t; }
[DllImport("user32.dll")] static extern bool EnumWindows(P p, IntPtr l);
[DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
[DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
[DllImport("user32.dll")] static extern bool GetLastInputInfo(ref L l);
[DllImport("kernel32.dll")] static extern uint GetTickCount();
[DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out R r);
[DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out R r);
[DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
[DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int t, uint f);
public static uint Idle() { L l = new L(); l.n = 8; GetLastInputInfo(ref l); return GetTickCount() - l.t; }
public static IntPtr Find(uint want, string cls) {
    IntPtr f = IntPtr.Zero;
    EnumWindows((h, l) => { uint p; GetWindowThreadProcessId(h, out p); var c = new StringBuilder(256); GetClassNameW(h, c, 256); if (p == want && c.ToString() == cls) { f = h; return false; } return true; }, IntPtr.Zero);
    return f;
} }
"@
[void][S]::SetProcessDPIAware()
$env:APPDATA = $App
$env:TEMP = $env:TMP = "$App\tmp"
[void](New-Item -ItemType Directory -Force "$App\tmp")
# A start of another build asks the copy that runs to end.
if (Get-Process BloodLX -ErrorAction SilentlyContinue) { 'BloodLX is running, and this start would close it'; exit 3 }
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 60 -and $h -eq [IntPtr]::Zero; $i++) {
    Start-Sleep -Milliseconds 80
    if ($p.HasExited) { "exited with $($p.ExitCode)"; exit 1 }
    $h = [S]::Find($p.Id, 'BloodUiWindowClass')
}
if ($h -eq [IntPtr]::Zero) { 'no window came'; $p.Kill(); exit 1 }
"window after $([int]((Get-Date) - $p.StartTime).TotalMilliseconds) ms"

# A place in % of the window as a mouse message carries it.
function Spot($v) {
    $x, $y = $v -split ','; $r = New-Object S+R; [void][S]::GetClientRect($h, [ref]$r)
    [IntPtr](([int]($r.b * [double]$y / 100) -shl 16) -bor [int]($r.r * [double]$x / 100))
}
function Press($v, $down, $up, $held) {
    $at = Spot $v
    foreach ($m in 0x200, $down, $up) { [void][S]::PostMessageW($h, $m, [IntPtr]([int]($m -eq $down) * $held), $at); Start-Sleep -Milliseconds 80 }
}
function Controls { [System.Windows.Automation.AutomationElement]::FromHandle($h).FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition) }

foreach ($s in ($Steps -split ';' | Where-Object { $_ })) {
    $k, $v = $s -split ':', 2
    switch ($k) {
        wait { Start-Sleep -Milliseconds ([int]([double]$v * 1000)) }
        idle { if ([S]::Idle() -lt [int]$v) { 'somebody is at the computer: the rest is left out'; $p.Kill(); exit 2 } }
        size { $x, $y = $v -split ','; [void][S]::SetWindowPos($h, [IntPtr]0, 0, 0, [int]$x, [int]$y, 0x16) }
        inv {
            $press = [System.Windows.Automation.InvokePattern]::Pattern
            $hit = @(Controls | Where-Object { $_.Current.Name -eq $v -and $_.GetSupportedPatterns() -contains $press })
            if ($hit.Count) { $hit[0].GetCurrentPattern($press).Invoke(); "pressed '$v'" } else { "no control '$v'" }
        }
        key { foreach ($m in (0x100, 0x00390001), (0x101, 0xC0390001)) { [void][S]::PostMessageW($h, $m[0], [IntPtr][int]$v, [IntPtr]([int64]$m[1])); Start-Sleep -Milliseconds 60 } }
        click { Press $v 0x201 0x202 1 }
        rclick { Press $v 0x204 0x205 2 }
        move { [void][S]::PostMessageW($h, 0x200, [IntPtr]0, (Spot $v)) }
        shot {
            $r = New-Object S+R; [void][S]::GetWindowRect($h, [ref]$r)
            $b = New-Object Drawing.Bitmap ($r.r - $r.l), ($r.b - $r.t); $g = [Drawing.Graphics]::FromImage($b)
            $dc = $g.GetHdc(); [void][S]::PrintWindow($h, $dc, 2); $g.ReleaseHdc($dc); $b.Save("$Out-$v.png")
            "shot $v $($b.Width)x$($b.Height)"
        }
        uia { Controls | Select-Object -First ([int]$v) | ForEach-Object { "$($_.Current.ControlType.ProgrammaticName -replace 'ControlType.', '') '$($_.Current.Name)'" } }
        info { $p.Refresh(); if ($p.HasExited) { "exited with $($p.ExitCode)" } else { "alive, visible $([S]::IsWindowVisible($h))" } }
        default { "unknown step '$k'" }
    }
}
$p.Refresh()
if (-not $p.HasExited) { $p.Kill() }
