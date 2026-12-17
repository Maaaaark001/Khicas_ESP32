param(
  [string]$Hwnd = '',
  [string]$Keys = '',
  [string]$Click = '',
  [double]$Wait = 1.5,
  [string]$Shot = ''
)

Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class WinFind {
  public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
  [DllImport("user32.dll")] public static extern int GetWindowTextLength(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
}
"@

function Find-Prime {
  param([string]$TitleContains)
  $list = New-Object System.Collections.Generic.List[IntPtr]
  $callback = [WinFind+EnumWindowsProc]{
    param($h, $l)
    if ([WinFind]::IsWindowVisible($h)) {
      $len = [WinFind]::GetWindowTextLength($h)
      if ($len -gt 0) {
        $sb = New-Object Text.StringBuilder ($len + 1)
        [void][WinFind]::GetWindowText($h, $sb, $sb.Capacity)
        if ($sb.ToString() -like "*$TitleContains*") { $list.Add($h) }
      }
    }
    return $true
  }
  [void][WinFind]::EnumWindows($callback, [IntPtr]::Zero)
  if ($list.Count -gt 0) { return $list[0] }
  return [IntPtr]::Zero
}

if ($Hwnd -eq '') { $Hwnd = ('0x{0:X}' -f (Find-Prime 'HP Prime').ToInt64()) }
Write-Output ("hwnd=" + $Hwnd)

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class PrimeDrive {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdcBmp, int flags);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern void keybd_event(byte bVk, byte bScan, uint flags, UIntPtr extra);
  public struct RECT { public int Left, Top, Right, Bottom; }

  public static void Click(int x, int y) {
    SetCursorPos(x, y);
    mouse_event(0x0002, 0, 0, 0, UIntPtr.Zero); // LEFTDOWN
    mouse_event(0x0004, 0, 0, 0, UIntPtr.Zero); // LEFTUP
  }

  public static void Type(string keys) {
    // tokens: {UP}{DOWN}{LEFT}{RIGHT}{ENTER}{BS}{DEL}{TAB}{ESC}{HOME}{END}{PGUP}{PGDN}
    int i = 0;
    while (i < keys.Length) {
      if (keys[i] == '{') {
        int j = keys.IndexOf('}', i);
        string code = keys.Substring(i + 1, j - i - 1);
        int vk = 0;
        switch (code) {
          case "UP": vk = 0x26; break;
          case "DOWN": vk = 0x28; break;
          case "LEFT": vk = 0x25; break;
          case "RIGHT": vk = 0x27; break;
          case "ENTER": vk = 0x0D; break;
          case "BS": vk = 0x08; break;
          case "DEL": vk = 0x2E; break;
          case "TAB": vk = 0x09; break;
          case "ESC": vk = 0x1B; break;
          case "HOME": vk = 0x24; break;
          case "END": vk = 0x23; break;
          case "PGUP": vk = 0x21; break;
          case "PGDN": vk = 0x22; break;
        }
        if (vk != 0) {
          keybd_event((byte)vk, 0, 0, UIntPtr.Zero);
          keybd_event((byte)vk, 0, 2, UIntPtr.Zero);
        }
        i = j + 1;
      } else {
        char c = keys[i];
        // unicode keydown+up via scancode 0 + KEYEVENTF_UNICODE
        keybd_event(0, (byte)c, 0, UIntPtr.Zero);
        keybd_event(0, (byte)c, 2, UIntPtr.Zero);
        i++;
      }
    }
  }
}
"@

$h = [IntPtr]::new([Convert]::ToInt64($Hwnd, 16))
[void][PrimeDrive]::SetForegroundWindow($h)
Start-Sleep -Milliseconds 300

if ($Click -ne '') {
  $parts = $Click.Split(',')
  [void][PrimeDrive]::Click([int]$parts[0], [int]$parts[1])
  Start-Sleep -Milliseconds 200
}
if ($Keys -ne '') { [PrimeDrive]::Type($Keys); Start-Sleep -Milliseconds 200 }
Start-Sleep -Seconds $Wait

if ($Shot -ne '') {
  $r = New-Object PrimeDrive+RECT
  [void][PrimeDrive]::GetWindowRect($h, [ref]$r)
  $w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top
  $bmp = New-Object System.Drawing.Bitmap $w, $ht
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  $ok = [PrimeDrive]::PrintWindow($h, $hdc, 3)
  $g.ReleaseHdc($hdc)
  $out = "C:\Users\Administrator\Documents\ESP32\Calc\logs\ux\" + $Shot
  $bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
  Write-Output ("saved " + $out + " " + $w + "x" + $ht + " printwindow=" + $ok)
}
