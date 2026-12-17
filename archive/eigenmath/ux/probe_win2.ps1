Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class WinProbe2 {
  public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
  [DllImport("user32.dll")] public static extern int GetWindowTextLength(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern IntPtr FindWindow(string cls, string title);
}
"@
$seen = 0
$callback = [WinProbe2+EnumWindowsProc]{
  param($h, $l)
  $script:seen++
  $len = [WinProbe2]::GetWindowTextLength($h)
  $sb = New-Object Text.StringBuilder 256
  [void][WinProbe2]::GetWindowText($h, $sb, 256)
  $vis = [WinProbe2]::IsWindowVisible($h)
  if ($len -gt 0 -or $vis) {
    Write-Output ("hwnd=" + $h.ToString() + " vis=" + $vis + " title='" + $sb.ToString() + "'")
  }
  return $true
}
[void][WinProbe2]::EnumWindows($callback, [IntPtr]::Zero)
Write-Output ("total enumerated: " + $seen)
$f = [WinProbe2]::FindWindow($null, "HP Prime")
Write-Output ("FindWindow HP Prime -> " + $f.ToString())
