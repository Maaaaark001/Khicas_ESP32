
import ctypes, sys, time, os
from ctypes import wintypes

user32 = ctypes.WinDLL('user32', use_last_error=True)
gdi32 = ctypes.WinDLL('gdi32', use_last_error=True)

WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

def find_window(substr):
    found = []
    def cb(h, l):
        if user32.IsWindowVisible(h):
            n = user32.GetWindowTextLengthW(h)
            if n:
                buf = ctypes.create_unicode_buffer(n + 1)
                user32.GetWindowTextW(h, buf, n + 1)
                if substr in buf.value:
                    found.append((h, buf.value))
        return True
    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return found

def rect(h):
    r = wintypes.RECT()
    user32.GetWindowRect(h, ctypes.byref(r))
    return (r.left, r.top, r.right - r.left, r.bottom - r.top)

def focus(h):
    fg = user32.GetForegroundWindow()
    tid_fg = user32.GetWindowThreadProcessId(fg, None)
    tid_me = ctypes.windll.kernel32.GetCurrentThreadId()
    user32.AttachThreadInput(tid_me, tid_fg, True)
    user32.SetForegroundWindow(h)
    user32.AttachThreadInput(tid_me, tid_fg, False)
    time.sleep(0.2)

def capture(h, path):
    w, ht = rect(h)[2], rect(h)[3]
    hdc_screen = user32.GetWindowDC(h)
    hdc = gdi32.CreateCompatibleDC(hdc_screen)
    bmp = gdi32.CreateCompatibleBitmap(hdc_screen, w, ht)
    gdi32.SelectObject(hdc, bmp)
    ok = user32.PrintWindow(h, hdc, 3)
    class BITMAPINFOHEADER(ctypes.Structure):
        _fields_ = [('biSize', wintypes.DWORD), ('biWidth', wintypes.LONG), ('biHeight', wintypes.LONG),
                    ('biPlanes', wintypes.WORD), ('biBitCount', wintypes.WORD), ('biCompression', wintypes.DWORD),
                    ('biSizeImage', wintypes.DWORD), ('biXPelsPerMeter', wintypes.LONG), ('biYPelsPerMeter', wintypes.LONG),
                    ('biClrUsed', wintypes.DWORD), ('biClrImportant', wintypes.DWORD)]
    bi = BITMAPINFOHEADER()
    bi.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bi.biWidth = w
    bi.biHeight = -ht
    bi.biPlanes = 1
    bi.biBitCount = 32
    buf = ctypes.create_string_buffer(w * ht * 4)
    gdi32.GetDIBits(hdc, bmp, 0, ht, buf, ctypes.byref(bi), 0)
    from PIL import Image
    img = Image.frombuffer('RGBA', (w, ht), buf, 'raw', 'BGRA', 0, 1).convert('RGB')
    img.save(path)
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(hdc)
    user32.ReleaseDC(h, hdc_screen)
    return ok, img.size

def key(h, vk, up=True):
    user32.PostMessageW(h, 0x0100, vk, 0)
    time.sleep(0.05)
    user32.PostMessageW(h, 0x0101, vk, 0)
    time.sleep(0.15)

def click(h, x, y):
    lp = (y << 16) | (x & 0xFFFF)
    user32.PostMessageW(h, 0x0200, 0, lp)
    user32.PostMessageW(h, 0x0201, 1, lp)
    user32.PostMessageW(h, 0x0202, 0, lp)
    time.sleep(0.25)

if __name__ == '__main__':
    cmd = sys.argv[1]
    wins = find_window('HP Prime')
    if not wins:
        print('no window'); sys.exit(1)
    h = wins[0][0]
    if cmd == 'list':
        for hh, t in wins:
            print(hex(hh), t, rect(hh))
    elif cmd == 'capture':
        focus(h)
        print(capture(h, sys.argv[2]))
    elif cmd == 'key':
        focus(h)
        for v in sys.argv[2:]:
            key(h, int(v, 0))
        print('keys sent')
    elif cmd == 'click':
        focus(h)
        click(h, int(sys.argv[2]), int(sys.argv[3]))
        print('clicked')
    elif cmd == 'move':
        user32.SetWindowPos(h, 0, int(sys.argv[2]), int(sys.argv[3]),
                            int(sys.argv[4]), int(sys.argv[5]), 0x0040)
        print('moved', rect(h))
