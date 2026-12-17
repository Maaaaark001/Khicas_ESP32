
import ctypes, sys, time
from ctypes import wintypes
from PIL import Image

user32 = ctypes.WinDLL('user32', use_last_error=True)
gdi32 = ctypes.WinDLL('gdi32', use_last_error=True)

ULONG_PTR = ctypes.c_ulonglong if ctypes.sizeof(ctypes.c_void_p) == 8 else ctypes.c_ulong

# Explicit prototypes: without restype the HWND-returning calls truncate to 32 bits.
for _n, _r, _a in [
    ('GetForegroundWindow', wintypes.HWND, []),
    ('GetWindowDC', wintypes.HDC, [wintypes.HWND]),
    ('GetWindowRect', wintypes.BOOL, [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]),
    ('PrintWindow', wintypes.BOOL, [wintypes.HWND, wintypes.HDC, wintypes.UINT]),
    ('ReleaseDC', ctypes.c_int, [wintypes.HWND, wintypes.HDC]),
    ('SetForegroundWindow', wintypes.BOOL, [wintypes.HWND]),
    ('BringWindowToTop', wintypes.BOOL, [wintypes.HWND]),
    ('SetActiveWindow', wintypes.HWND, [wintypes.HWND]),
    ('ShowWindow', wintypes.BOOL, [wintypes.HWND, ctypes.c_int]),
    ('SetCursorPos', wintypes.BOOL, [ctypes.c_int, ctypes.c_int]),
    ('AttachThreadInput', wintypes.BOOL, [wintypes.DWORD, wintypes.DWORD, wintypes.BOOL]),
    ('GetWindowThreadProcessId', wintypes.DWORD, [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]),
]:
    _f = getattr(user32, _n)
    _f.restype = _r
    _f.argtypes = _a
gdi32.CreateCompatibleDC.restype = wintypes.HDC
gdi32.CreateCompatibleDC.argtypes = [wintypes.HDC]
gdi32.CreateCompatibleBitmap.restype = wintypes.HBITMAP
gdi32.CreateCompatibleBitmap.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int]
gdi32.SelectObject.restype = wintypes.HGDIOBJ
gdi32.SelectObject.argtypes = [wintypes.HDC, wintypes.HGDIOBJ]
gdi32.DeleteObject.argtypes = [wintypes.HGDIOBJ]
gdi32.DeleteDC.argtypes = [wintypes.HDC]
gdi32.GetDIBits.restype = ctypes.c_int
gdi32.GetDIBits.argtypes = [wintypes.HDC, wintypes.HBITMAP, wintypes.UINT, wintypes.UINT,
                            ctypes.c_void_p, ctypes.c_void_p, wintypes.UINT]

class MOUSEINPUT(ctypes.Structure):
    _fields_ = [('dx', wintypes.LONG), ('dy', wintypes.LONG), ('mouseData', wintypes.DWORD),
                ('dwFlags', wintypes.DWORD), ('time', wintypes.DWORD), ('dwExtraInfo', ULONG_PTR)]

class KEYBDINPUT(ctypes.Structure):
    _fields_ = [('wVk', wintypes.WORD), ('wScan', wintypes.WORD), ('dwFlags', wintypes.DWORD),
                ('time', wintypes.DWORD), ('dwExtraInfo', ULONG_PTR)]

class HARDWAREINPUT(ctypes.Structure):
    _fields_ = [('uMsg', wintypes.DWORD), ('wParamL', wintypes.WORD), ('wParamH', wintypes.WORD)]

class _INPUTunion(ctypes.Union):
    _fields_ = [('mi', MOUSEINPUT), ('ki', KEYBDINPUT), ('hi', HARDWAREINPUT)]

class INPUT(ctypes.Structure):
    _fields_ = [('type', wintypes.DWORD), ('u', _INPUTunion)]

def send(*inputs):
    arr = (INPUT * len(inputs))(*inputs)
    user32.SendInput(len(inputs), arr, ctypes.sizeof(INPUT))

def key_down(vk):
    i = INPUT(); i.type = 1; i.u.ki.wVk = vk; i.u.ki.dwFlags = 0
    send(i)

def key_up(vk):
    i = INPUT(); i.type = 1; i.u.ki.wVk = vk; i.u.ki.dwFlags = 2
    send(i)

def press(vk, hold=0.05):
    key_down(vk); time.sleep(hold); key_up(vk); time.sleep(0.12)

def click(x, y):
    user32.SetCursorPos(int(x), int(y))
    time.sleep(0.05)
    i = INPUT(); i.type = 0; i.u.mi.dwFlags = 2   # LEFTDOWN
    send(i)
    time.sleep(0.06)
    i = INPUT(); i.type = 0; i.u.mi.dwFlags = 4   # LEFTUP
    send(i)
    time.sleep(0.3)

def type_text(s):
    for ch in s:
        i = INPUT(); i.type = 1; i.u.ki.wVk = 0; i.u.ki.wScan = ord(ch); i.u.ki.dwFlags = 4
        d = INPUT(); d.type = 1; d.u.ki.wVk = 0; d.u.ki.wScan = ord(ch); d.u.ki.dwFlags = 4 | 2
        send(i, d)
        time.sleep(0.03)
    time.sleep(0.15)

WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

def find_window(substr='HP Prime'):
    found = []
    def cb(h, l):
        if user32.IsWindowVisible(h):
            n = user32.GetWindowTextLengthW(h)
            if n:
                buf = ctypes.create_unicode_buffer(n + 1)
                user32.GetWindowTextW(h, buf, n + 1)
                if substr in buf.value:
                    found.append(h)
        return True
    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return found

def rect(h):
    r = wintypes.RECT(); user32.GetWindowRect(h, ctypes.byref(r))
    return (r.left, r.top, r.right - r.left, r.bottom - r.top)

def focus(h):
    if user32.GetForegroundWindow() == h:
        return True
    press(0x12)               # a synthetic ALT press releases the foreground lock
    time.sleep(0.1)
    user32.ShowWindow(h, 6)   # SW_MINIMIZE then restore: the classic legal way
    user32.ShowWindow(h, 9)
    user32.BringWindowToTop(h)
    fg = user32.GetForegroundWindow()
    tid_fg = user32.GetWindowThreadProcessId(fg, None)
    tid_me = ctypes.windll.kernel32.GetCurrentThreadId()
    user32.AttachThreadInput(tid_me, tid_fg, True)
    user32.SetForegroundWindow(h)
    user32.SetActiveWindow(h)
    user32.AttachThreadInput(tid_me, tid_fg, False)
    time.sleep(0.3)
    return user32.GetForegroundWindow() == h

def capture(h, path):
    w, ht = rect(h)[2], rect(h)[3]
    hdc_screen = user32.GetWindowDC(h)
    hdc = gdi32.CreateCompatibleDC(hdc_screen)
    bmp = gdi32.CreateCompatibleBitmap(hdc_screen, w, ht)
    gdi32.SelectObject(hdc, bmp)
    user32.PrintWindow(h, hdc, 3)
    class BIH(ctypes.Structure):
        _fields_ = [('biSize', wintypes.DWORD), ('biWidth', wintypes.LONG), ('biHeight', wintypes.LONG),
                    ('biPlanes', wintypes.WORD), ('biBitCount', wintypes.WORD), ('biCompression', wintypes.DWORD),
                    ('biSizeImage', wintypes.DWORD), ('biXPelsPerMeter', wintypes.LONG), ('biYPelsPerMeter', wintypes.LONG),
                    ('biClrUsed', wintypes.DWORD), ('biClrImportant', wintypes.DWORD)]
    bi = BIH(); bi.biSize = ctypes.sizeof(BIH); bi.biWidth = w; bi.biHeight = -ht
    bi.biPlanes = 1; bi.biBitCount = 32
    buf = ctypes.create_string_buffer(w * ht * 4)
    gdi32.GetDIBits(hdc, bmp, 0, ht, buf, ctypes.byref(bi), 0)
    img = Image.frombuffer('RGBA', (w, ht), buf, 'raw', 'BGRA', 0, 1).convert('RGB')
    img.save(path)
    gdi32.DeleteObject(bmp); gdi32.DeleteDC(hdc); user32.ReleaseDC(h, hdc_screen)
    return img.size

if __name__ == '__main__':
    wins = find_window()
    if not wins:
        print('no window'); sys.exit(1)
    h = wins[0]
    cmd = sys.argv[1]
    ok = focus(h)
    print('focused', ok, rect(h))
    if cmd == 'capture':
        print(capture(h, sys.argv[2]))
    elif cmd == 'click':
        click(int(sys.argv[2]), int(sys.argv[3]))
        print('clicked')
    elif cmd == 'key':
        for v in sys.argv[2:]:
            press(int(v, 0))
        print('keys')
    elif cmd == 'type':
        type_text(sys.argv[2])
        print('typed')
    elif cmd == 'shot':
        print(capture(h, sys.argv[2]))
