Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class ChildEnum {
  public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
  [DllImport("user32.dll")] public static extern int GetWindowTextLength(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr parent, EnumWindowsProc cb, IntPtr lParam);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr hWnd, StringBuilder sb, int max);
}
"@
$list = New-Object System.Collections.Generic.List[IntPtr]
$cb = [ChildEnum+EnumWindowsProc]{
  param($h, $l)
  if ([ChildEnum]::IsWindowVisible($h)) {
    $len = [ChildEnum]::GetWindowTextLength($h)
    if ($len -gt 0) {
      $sb = New-Object Text.StringBuilder ($len + 1)
      [void][ChildEnum]::GetWindowText($h, $sb, $sb.Capacity)
      if ($sb.ToString() -like '*HP Prime*') { $list.Add($h) }
    }
  }
  return $true
}
[void][ChildEnum]::EnumWindows($cb, [IntPtr]::Zero)
$h = $list[0]
Write-Output ("parent=" + $h.ToString())
$ccb = [ChildEnum+EnumWindowsProc]{
  param($ch, $l)
  $csb = New-Object Text.StringBuilder 256
  [void][ChildEnum]::GetClassName($ch, $csb, 256)
  $tsb = New-Object Text.StringBuilder 256
  [void][ChildEnum]::GetWindowText($ch, $tsb, 256)
  Write-Output ("child=" + $ch.ToString() + " class=" + $csb.ToString() + " text='" + $tsb.ToString() + "'")
  return $true
}
[void][ChildEnum]::EnumChildWindows($h, $ccb, [IntPtr]::Zero)
