$exe = 'C:\Program Files\HP\HP Prime Virtual Calculator\HPPrime.exe'
$p = Start-Process -FilePath $exe -PassThru
Write-Output ("pid=" + $p.Id)
Start-Sleep -Seconds 20

Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class WinEnum {
  public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
  [DllImport("user32.dll")] public static extern int GetWindowTextLength(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
  public struct RECT { public int Left, Top, Right, Bottom; }
}
"@

$found = New-Object System.Collections.Generic.List[object]
$callback = [WinEnum+EnumWindowsProc]{
  param($hWnd, $lParam)
  if ([WinEnum]::IsWindowVisible($hWnd)) {
    $len = [WinEnum]::GetWindowTextLength($hWnd)
    if ($len -gt 0) {
      $sb = New-Object Text.StringBuilder ($len + 1)
      [void][WinEnum]::GetWindowText($hWnd, $sb, $sb.Capacity)
      $r = New-Object WinEnum+RECT
      [void][WinEnum]::GetWindowRect($hWnd, [ref]$r)
      $found.Add([pscustomobject]@{ hwnd = ('0x{0:X}' -f $hWnd.ToInt64()); title = $sb.ToString(); rect = "$($r.Left) $($r.Top) $($r.Right) $($r.Bottom)" })
    }
  }
  return $true
}
[void][WinEnum]::EnumWindows($callback, [IntPtr]::Zero)
$found | ForEach-Object { Write-Output ("{0} | {1} | {2}" -f $_.hwnd, $_.title, $_.rect) }
