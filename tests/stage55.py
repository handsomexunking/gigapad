"""Run v1.0.0 closeout tests in a disposable portable install."""
import ctypes as c
from ctypes import wintypes as w
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from gui_stage3 import u, wait_for, root, CSV, FIND, NEXT, CLOSE


def exercise(folder, args, attribute):
    exe = folder / "gigapad.exe"
    path = folder / "sample.csv"
    original = path.read_bytes()
    title = path.name + "  —  GigaPad [只读]"
    app = subprocess.Popen([exe, *(path if arg == "FILE" else arg for arg in args)])
    try:
        win = wait_for(lambda: u.FindWindowW("GigaPadEditor", title))
        pid = w.DWORD()
        u.GetWindowThreadProcessId(win, c.byref(pid))
        assert pid.value == app.pid
        wait_for(lambda: u.GetPropW(win, "GigaPad.OpenUs"))

        def send(hwnd, msg, a=0, b=0):
            out = c.c_size_t()
            assert u.SendMessageTimeoutW(hwnd, msg, a, b, 2, 3000, c.byref(out))
            return out.value

        def caption():
            buf = c.create_unicode_buffer(256)
            u.GetWindowTextW(win, buf, 256)
            return buf.value

        def action(n):
            send(win, 0x111, n)

        for ch in "X改\r\t":
            send(win, 0x102, ord(ch))
        send(win, 0x10f, 0, 0x800)
        for code in (8, 46):
            send(win, 0x100, code)
        for n in (27, 25, 26, 2, 3, 4, 16, 17, 18, 44, 45, 80):
            action(n)
        assert not u.GetDlgItem(win, 102) and caption() == title and u.IsWindowEnabled(win)
        action(CSV)
        action(FIND)
        field = u.GetDlgItem(win, 101)
        query = c.create_unicode_buffer("hit")
        assert send(field, 0xc, 0, c.addressof(query))
        action(NEXT)
        wait_for(lambda: u.GetPropW(field, "GigaPad.MatchEnd") == 12)
        action(CLOSE)
        action(40)
        assert caption() == (title if attribute else title.removesuffix(" [只读]"))
        if attribute:
            send(win, 0x102, ord("X"))
            assert caption() == title
        send(win, 0x10)
        assert app.wait(10) == 0 and path.read_bytes() == original
    finally:
        if app.poll() is None:
            app.terminate()
            app.wait(10)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir=root / "build") as temp:
        folder = Path(temp)
        if "--gui" not in sys.argv:
            subprocess.run([root / "build/test_stage55.exe", folder], check=True, timeout=240)
        path = folder / "sample.csv"
        path.write_bytes(b"id,value\nhit,hit\nno,b\nhit,c\n")
        # The Explorer save dialog needs the shell on a standard desktop.
        # Only the private window station runs clipboard operations.
        for mode in ("clipboard", "dialogs"):
            subprocess.run([root / "build/window55.exe", folder, mode], check=True, timeout=25)
        shutil.copyfile(root / "build/gigapad.exe", folder / "gigapad.exe")
        for flag in ("-r", "--read-only"):
            for args in ([flag, "FILE"], ["FILE", flag]):
                exercise(folder, args, False)
        path.chmod(0o444)
        try:
            exercise(folder, ["FILE"], True)
        finally:
            path.chmod(0o666)
        print("Read-only CLI both orders and FILE_ATTRIBUTE_READONLY passed")
