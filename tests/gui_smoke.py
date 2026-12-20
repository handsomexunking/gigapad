"""Launch the built editor against disposable samples. No global keystrokes or clipboard writes."""
import argparse
import ctypes as c
from ctypes import wintypes as w
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile
import time

root = Path(__file__).resolve().parents[1]
u = c.WinDLL("user32", use_last_error=True)
u.SetProcessDpiAwarenessContext(c.c_void_p(-4))
u.FindWindowW.argtypes = [w.LPCWSTR, w.LPCWSTR]
u.FindWindowW.restype = w.HWND
u.GetWindowThreadProcessId.argtypes = [w.HWND, c.POINTER(w.DWORD)]
u.GetWindowTextW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
u.GetDpiForWindow.argtypes = [w.HWND]
u.GetScrollPos.argtypes = [w.HWND, c.c_int]
u.GetPropW.argtypes = [w.HWND, w.LPCWSTR]
u.GetPropW.restype = c.c_size_t
u.GetWindow.argtypes = [w.HWND, w.UINT]
u.GetWindow.restype = w.HWND
u.PostMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
u.IsWindowEnabled.argtypes = [w.HWND]
u.SendMessageTimeoutW.argtypes = [w.HWND,w.UINT,w.WPARAM,w.LPARAM,w.UINT,w.UINT,c.POINTER(c.c_size_t)]


def peak(app):
    class Counters(c.Structure):
        _fields_ = [("cb", w.DWORD), ("faults", w.DWORD), ("peak", c.c_size_t),
                    ("rest", c.c_size_t * 7)]
    m = Counters()
    m.cb = c.sizeof(m)
    assert c.windll.psapi.GetProcessMemoryInfo(w.HANDLE(int(app._handle)),c.byref(m),m.cb)
    return m.peak


def wait_for(fn, timeout=15):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        value = fn()
        if value:
            return value
        time.sleep(.02)
    raise TimeoutError(fn)


def digest(path, prefix=b""):
    with path.open("rb") as f:
        assert f.read(len(prefix)) == prefix
        return hashlib.file_digest(f, "sha256").digest()


def exercise(path, encoding, capture):
    expected = path.name + "  —  GigaPad"
    start = time.perf_counter()
    app = subprocess.Popen([root / "build/gigapad.exe", path], cwd=root)
    try:
        def find():
            assert app.poll() is None, app.returncode
            hwnd = u.FindWindowW("GigaPadEditor", expected)
            pid = w.DWORD()
            if hwnd:
                u.GetWindowThreadProcessId(hwnd, c.byref(pid))
            return hwnd if pid.value == app.pid else None

        win = wait_for(find)

        def send(msg, a=0, b=0):
            result = c.c_size_t()
            if not u.SendMessageTimeoutW(win, msg, a, b, 2, 5000, c.byref(result)):
                raise c.WinError(c.get_last_error())
            return result.value

        def title():
            s = c.create_unicode_buffer(1024)
            u.GetWindowTextW(win, s, 1024)
            return s.value

        send(0)
        print(encoding, "launch to title and WM_NULL %.1f ms" % ((time.perf_counter()-start)*1000), flush=True)
        micros = wait_for(lambda: u.GetPropW(win, "GigaPad.OpenUs"))
        print(encoding, "open to first EndDraw %.3f ms" % (micros/1000), flush=True)
        time.sleep(.35)
        if capture:
            from PIL import ImageGrab
            ImageGrab.grab(window=win).save(root / "build" / (encoding + "-gui.png"))
        original = digest(path)
        # Keep jumping while indexing, until the real final page is reachable.
        def bottom():
            send(0x115, 7)
            n = u.GetScrollPos(win, 1)
            if path.stat().st_size == 2**31:
                total = 26023497 if encoding=="utf-8" else 27349190
                return total - 100 < n < total
            return n > 100
        wait_for(bottom, 60)
        high_water = peak(app)
        print("bottom scroll pos", u.GetScrollPos(win, 1), "peak WS", high_water, flush=True)
        send(0x115, 6)
        wait_for(lambda: u.GetScrollPos(win, 1) == 0)
        send(0x20A, (120 << 16) | 8)  # Ctrl-wheel
        send(0x111, 6)  # reset zoom
        send(0x100, 0x22)  # PageDown
        send(0x100, 0x21)  # PageUp
        send(0x100, 0x24)  # Home
        # Drag from the gutter through part of the header, overwrite, undo.
        scale = u.GetDpiForWindow(win) / 96
        def point(x, y):
            return round(x * scale) | (round(y * scale) << 16)
        send(0x201, 1, point(15,58))
        send(0x200, 1, point(140,58))
        send(0x202, 0, point(140,58))
        send(0x102, ord("字"))
        assert title().startswith("* ")
        send(0x111, 3)
        assert title() == expected
        send(0x100, 0x25)  # collapse selection at the left edge
        send(0x100, 0x24)
        send(0x102, ord("新"))
        assert title().startswith("* ")
        send(0x111, 3)  # Undo
        assert title() == expected
        send(0x111, 4)  # Redo
        assert title().startswith("* ")
        assert u.PostMessageW(win, 0x10, 0, 0)
        def confirm():
            dialog = u.GetWindow(win, 6)  # GW_ENABLEDPOPUP
            if not dialog or dialog == win or u.IsWindowEnabled(win):
                return None
            pid = w.DWORD()
            u.GetWindowThreadProcessId(dialog, c.byref(pid))
            return dialog if pid.value == app.pid else None
        prompt = wait_for(confirm, 5)
        assert u.PostMessageW(prompt, 0x111, 2, 0)  # IDCANCEL
        wait_for(lambda: u.IsWindowEnabled(win), 5)
        assert title().startswith("* ")
        start = time.perf_counter()
        send(0x111, 2)  # Save
        wait_for(lambda: title() == expected, 120)
        print(encoding, "save + remap %.3f s" % (time.perf_counter()-start), flush=True)
        send(0x10)
        assert app.wait(10) == 0
        assert digest(path, "新".encode(encoding)) == original
        print(encoding, "prefix and all remaining bytes verified", flush=True)
        return micros, high_water
    finally:
        if app.poll() is None:
            app.terminate()
            app.wait(10)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--mib", type=int, default=4)
    parser.add_argument("--capture", action="store_true")
    args = parser.parse_args()
    measurements = []
    with tempfile.TemporaryDirectory(dir=root / "build") as tmp:
        for enc in ("utf-8","gbk"):
            path = Path(tmp) / ("窗口测试 " + enc + ".csv")
            subprocess.run([sys.executable,root / "scripts/gen_test_csv.py",path,"--direct",
                            "--encoding",enc,"--mib",str(args.mib)], check=True)
            measurements.append(exercise(path, enc, args.capture))
    if args.mib == 2048:
        assert max(ws for _,ws in measurements) < 60_000_000, "peak working set >= 60 MB"
        assert max(us for us,_ in measurements) < 50_000, "file open to first draw >= 50 ms"
