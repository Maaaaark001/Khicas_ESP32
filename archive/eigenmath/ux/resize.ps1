Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class WinResize {
  public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
  [DllImport("user32.dll")] public static extern int GetWindowTextLength(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr hWnd, IntPtr after, int x, int y, int cx, int cy, uint flags);
}
"@
$list = New-Object System.Collections.Generic.List[IntPtr]
$cb = [WinResize+EnumWindowsProc]{
  param($h, $l)
  if ([WinResize]::IsWindowVisible($h)) {
    $len = [WinResize]::GetWindowTextLength($h)
    if ($len -gt 0) {
      $sb = New-Object Text.StringBuilder ($len + 1)
      [void][WinResize]::GetWindowText($h, $sb, $sb.Capacity)
      if ($sb.ToString() -like '*HP Prime*') { $list.Add($h) }
    }
  }
  return $true
}
[void][WinResize]::EnumWindows($cb, [IntPtr]::Zero)
$h = $list[0]
# SWP_NOZORDER=0x04, SWP_NOACTIVATE=0x10
[void][WinResize]::SetWindowPos($h, [IntPtr]::Zero, 100, 40, 520, 1500, 0x14)
Start-Sleep -Seconds 2
Write-Output ("resized " + $h.ToString())
