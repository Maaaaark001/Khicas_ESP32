Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class WinProbe {
  public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
  [DllImport("user32.dll")] public static extern int GetWindowTextLength(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
}
"@
$callback = [WinProbe+EnumWindowsProc]{
  param($h, $l)
  if ([WinProbe]::IsWindowVisible($h)) {
    $len = [WinProbe]::GetWindowTextLength($h)
    if ($len -gt 0) {
      $sb = New-Object Text.StringBuilder ($len + 1)
      [void][WinProbe]::GetWindowText($h, $sb, $sb.Capacity)
      $t = $sb.ToString()
      if ($t -like '*HP*') { Write-Output ("FOUND " + $h.ToString() + " title='" + $t + "'") }
    }
  }
  return $true
}
[void][WinProbe]::EnumWindows($callback, [IntPtr]::Zero)
Write-Output "done"
