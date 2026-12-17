param([int]$Code = 0, [double]$Wait = 1.5, [string]$Shot = '')
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class CharSend {
  public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
  [DllImport("user32.dll")] public static extern int GetWindowTextLength(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern IntPtr PostMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdcBmp, int flags);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
  public struct RECT { public int Left, Top, Right, Bottom; }
  public static IntPtr Find(string contains) {
    var list = new System.Collections.Generic.List<IntPtr>();
    EnumWindowsProc cb = (h, l) => {
      if (IsWindowVisible(h)) {
        int len = GetWindowTextLength(h);
        if (len > 0) {
          var sb = new StringBuilder(len + 1);
          GetWindowText(h, sb, sb.Capacity);
          if (sb.ToString().Contains(contains)) list.Add(h);
        }
      }
      return true;
    };
    EnumWindows(cb, IntPtr.Zero);
    return list.Count > 0 ? list[0] : IntPtr.Zero;
  }
}
"@
$h = [CharSend]::Find("HP Prime")
if ($h -eq [IntPtr]::Zero) { Write-Output "no window"; exit 1 }
if ($Code -ne 0) {
  [void][CharSend]::PostMessage($h, 0x0102, [IntPtr]$Code, [IntPtr]0)
  Write-Output ("sent WM_CHAR code " + $Code)
}
Start-Sleep -Seconds $Wait
if ($Shot -ne '') {
  $r = New-Object CharSend+RECT
  [void][CharSend]::GetWindowRect($h, [ref]$r)
  $w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top
  $bmp = New-Object System.Drawing.Bitmap $w, $ht
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  [void][CharSend]::PrintWindow($h, $hdc, 3)
  $g.ReleaseHdc($hdc)
  $out = "C:\Users\Administrator\Documents\ESP32\Calc\logs\ux\" + $Shot
  $bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
  Write-Output ("saved " + $out)
}
