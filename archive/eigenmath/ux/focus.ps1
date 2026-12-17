Add-Type @"
using System;
using System.Runtime.InteropServices;
public class Focus {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint pid);
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool attach);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int cmd);
}
"@
$list = New-Object System.Collections.Generic.List[IntPtr]
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class WinFind2 {
  public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
  [DllImport("user32.dll")] public static extern int GetWindowTextLength(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
}
"@
$cb = [WinFind2+EnumWindowsProc]{
  param($h, $l)
  if ([WinFind2]::IsWindowVisible($h)) {
    $len = [WinFind2]::GetWindowTextLength($h)
    if ($len -gt 0) {
      $sb = New-Object Text.StringBuilder ($len + 1)
      [void][WinFind2]::GetWindowText($h, $sb, $sb.Capacity)
      if ($sb.ToString() -like '*HP Prime*') { $list.Add($h) }
    }
  }
  return $true
}
[void][WinFind2]::EnumWindows($cb, [IntPtr]::Zero)
$h = $list[0]
Write-Output ("target=" + $h.ToString())
$fg = [Focus]::GetForegroundWindow()
Write-Output ("foreground before=" + $fg.ToString())
$ok = [Focus]::SetForegroundWindow($h)
Start-Sleep -Milliseconds 500
$fg2 = [Focus]::GetForegroundWindow()
Write-Output ("setforeground=" + $ok + " foreground after=" + $fg2.ToString())

# AttachThreadInput trick
$tid = [Focus]::GetWindowThreadProcessId($fg2, [ref]$null)
$my = [Focus]::GetCurrentThreadId()
[void][Focus]::AttachThreadInput($my, $tid, $true)
[void][Focus]::SetForegroundWindow($h)
[void][Focus]::AttachThreadInput($my, $tid, $false)
Start-Sleep -Milliseconds 500
$fg3 = [Focus]::GetForegroundWindow()
Write-Output ("foreground after attach=" + $fg3.ToString())
[void][Focus]::ShowWindow($h, 9)  # SW_RESTORE
Start-Sleep -Milliseconds 300
$fg4 = [Focus]::GetForegroundWindow()
Write-Output ("foreground after restore=" + $fg4.ToString())
