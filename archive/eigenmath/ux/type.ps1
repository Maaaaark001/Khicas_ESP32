param(
  [string]$Keys = '',
  [double]$Wait = 1.5,
  [string]$Shot = '',
  [string]$Click = ''
)

Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class PrimeMsg {
  public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
  [DllImport("user32.dll")] public static extern int GetWindowTextLength(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern IntPtr PostMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdcBmp, int flags);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
  public struct RECT { public int Left, Top, Right, Bottom; }

  static IntPtr Find(string contains) {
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

  public static IntPtr FindPrime() { return Find("HP Prime"); }

  public static void SendKey(IntPtr h, int vk, int sc) {
    uint down = 0x00000001u | (uint)((uint)sc << 16);
    uint up = 0xC0000001u | (uint)((uint)sc << 16);
    PostMessage(h, 0x0100, (IntPtr)vk, new IntPtr(unchecked((long)down)));
    PostMessage(h, 0x0101, (IntPtr)vk, new IntPtr(unchecked((long)up)));
  }
  public static void SendChar(IntPtr h, char c) {
    PostMessage(h, 0x0102, (IntPtr)c, IntPtr.Zero);   // WM_CHAR
  }
  public static void Capture(IntPtr h, string outPath) {
    RECT r; GetWindowRect(h, out r);
    int w = r.Right - r.Left, ht = r.Bottom - r.Top;
    var bmp = new System.Drawing.Bitmap(w, ht);
    var g = System.Drawing.Graphics.FromImage(bmp);
    IntPtr hdc = g.GetHdc();
    PrintWindow(h, hdc, 3);
    g.ReleaseHdc(hdc);
    bmp.Save(outPath, System.Drawing.Imaging.ImageFormat.Png);
  }
}
"@

$h = [PrimeMsg]::FindPrime()
if ($h -eq [IntPtr]::Zero) { Write-Output "no window"; exit 1 }
Write-Output ("hwnd=" + $h.ToString())
[void][PrimeMsg]::PostMessage($h, 0x0006, [IntPtr]1, [IntPtr]0)  # WM_ACTIVATE
Start-Sleep -Milliseconds 100
[void][PrimeMsg]::PostMessage($h, 0x0007, [IntPtr]0, [IntPtr]0)  # WM_SETFOCUS
Start-Sleep -Milliseconds 200

if ($Click -ne '') {
  $parts = $Click.Split(',')
  $cx = [int]$parts[0]; $cy = [int]$parts[1]
  $lp = ($cy -shl 16) -bor $cx
  [void][PrimeMsg]::PostMessage($h, 0x0201, [IntPtr]1, [IntPtr]$lp)  # WM_LBUTTONDOWN
  Start-Sleep -Milliseconds 80
  [void][PrimeMsg]::PostMessage($h, 0x0202, [IntPtr]0, [IntPtr]$lp)  # WM_LBUTTONUP
  Start-Sleep -Milliseconds 300
  Write-Output ("clicked " + $cx + "," + $cy)
}

$i = 0
while ($i -lt $Keys.Length) {
  if ($Keys[$i] -eq '{') {
    $j = $Keys.IndexOf('}', $i)
    $code = $Keys.Substring($i + 1, $j - $i - 1)
    $vk = 0
    if ($code -eq "UP") { $vk = 0x26 }
    elseif ($code -eq "DOWN") { $vk = 0x28 }
    elseif ($code -eq "LEFT") { $vk = 0x25 }
    elseif ($code -eq "RIGHT") { $vk = 0x27 }
    elseif ($code -eq "ENTER") { $vk = 0x0D }
    elseif ($code -eq "BS") { $vk = 0x08 }
    elseif ($code -eq "DEL") { $vk = 0x2E }
    elseif ($code -eq "TAB") { $vk = 0x09 }
    elseif ($code -eq "ESC") { $vk = 0x1B }
    elseif ($code -eq "HOME") { $vk = 0x24 }
    elseif ($code -eq "END") { $vk = 0x23 }
    elseif ($code -eq "PGUP") { $vk = 0x21 }
    elseif ($code -eq "PGDN") { $vk = 0x22 }
    $sc = 0
    if ($code -eq "ENTER") { $sc = 0x1C }
    elseif ($code -eq "UP") { $sc = 0x48 }
    elseif ($code -eq "DOWN") { $sc = 0x50 }
    elseif ($code -eq "LEFT") { $sc = 0x4B }
    elseif ($code -eq "RIGHT") { $sc = 0x4D }
    elseif ($code -eq "BS") { $sc = 0x0E }
    elseif ($code -eq "DEL") { $sc = 0x53 }
    if ($vk -ne 0) { [PrimeMsg]::SendKey($h, $vk, $sc) }
    $i = $j + 1
  } else {
    [PrimeMsg]::SendChar($h, $Keys[$i])
    $i++
  }
  Start-Sleep -Milliseconds 40
}
Start-Sleep -Seconds $Wait
if ($Shot -ne '') {
  $out = "C:\Users\Administrator\Documents\ESP32\Calc\logs\ux\" + $Shot
  [PrimeMsg]::Capture($h, $out)
  Write-Output ("saved " + $out)
}
