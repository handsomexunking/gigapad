"""Exercise a disposable, isolated portable install and the native v1 tests."""
import ctypes as c
from ctypes import wintypes as w
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from gui_stage3 import u, root, wait_for, NEXT

REPLACE, ONE, ALL, NEW = range(16, 20)
DARK = 34


def gui(folder):
    app_path = folder / "gigapad.exe"
    shutil.copyfile(root / "build/gigapad.exe", app_path)
    nested = folder / ("长 路径" * 32) / ("备份目录" * 28)
    nested.mkdir(parents=True)
    name = nested / "焦点 🐾 1.csv"
    assert len(str(name)) > 260
    name.write_bytes(b"cat cat cat\n")
    title = name.name + "  —  GigaPad"
    app = subprocess.Popen([app_path, str(name).removeprefix("\\\\?\\")])
    try:
        def own(window):
            pid = w.DWORD()
            if window:
                u.GetWindowThreadProcessId(window, c.byref(pid))
            return window if pid.value == app.pid else None

        win = wait_for(lambda: own(u.FindWindowW("GigaPadEditor", title)))
        wait_for(lambda: u.GetPropW(win, "GigaPad.OpenUs"))

        def send(hwnd, msg, a=0, b=0):
            out = c.c_size_t()
            assert u.SendMessageTimeoutW(hwnd, msg, a, b, 2, 5000, c.byref(out))
            return out.value

        def command(n):
            send(win, 0x111, n)

        def caption():
            buf = c.create_unicode_buffer(512)
            u.GetWindowTextW(win, buf, 512)
            return buf.value

        def prompt(choice):
            def dialog():
                handle = own(u.GetWindow(win, 6))
                return handle if handle and handle != win and not u.IsWindowEnabled(win) else None
            popup = wait_for(dialog, 10)
            assert u.PostMessageW(popup, 0x111, choice, 0)
            wait_for(lambda: u.IsWindowEnabled(win))

        def set_text(ctrl, text):
            data = c.create_unicode_buffer(text)
            assert send(ctrl, 0xc, 0, c.addressof(data))

        command(DARK)
        command(REPLACE)
        find, repl = [u.GetDlgItem(win, n) for n in (101, 102)]
        assert find and repl and send(find, 0xd5) == 4096
        set_text(find, "cat")
        assert u.PostMessageW(find, 0x100, 9, 0)  # Tab to replacement

        class Info(c.Structure):
            _fields_ = [("size", w.DWORD), ("flags", w.DWORD), ("active", w.HWND),
                        ("focus", w.HWND), ("handles", w.HWND * 4), ("rect", w.RECT)]

        def focused():
            info = Info()
            info.size = c.sizeof(info)
            tid = u.GetWindowThreadProcessId(win, None)
            return u.GetGUIThreadInfo(tid, c.byref(info)) and info.focus == repl

        wait_for(focused)
        set_text(repl, "新")
        send(win, 0x102, ord("漏"))
        send(win, 0x100, 0x2e)
        send(win, 0x10f, 0, 0x800)
        assert caption() == title
        command(NEXT)
        wait_for(lambda: u.GetPropW(find, "GigaPad.MatchEnd") == 3)
        assert u.PostMessageW(find, 0x100, 0x72, 0)  # F3
        wait_for(lambda: u.GetPropW(find, "GigaPad.MatchEnd") == 7)
        command(ONE)
        wait_for(lambda: u.GetPropW(find, "GigaPad.MatchEnd") == 11)
        assert caption().startswith("* ")
        command(3)
        assert caption() == title
        command(4)
        command(2)
        wait_for(lambda: caption() == title)
        assert name.read_bytes() == "cat 新 cat\n".encode()
        command(REPLACE)
        find, repl = [u.GetDlgItem(win, n) for n in (101, 102)]
        set_text(find, "cat")
        set_text(repl, "bird")
        command(NEXT)
        wait_for(lambda: u.GetPropW(find, "GigaPad.MatchEnd") == 3)
        assert u.PostMessageW(win, 0x111, ALL, 0)
        prompt(6)  # IDYES
        wait_for(lambda: name.read_bytes() == "bird 新 bird\n".encode())
        wait_for(lambda: not u.GetDlgItem(win, 101))
        wait_for(lambda: u.GetPropW(win, 'GigaPad.SaveGeneration') == 2)
        # An external editor swaps out the open file via a backup name.
        name.rename(name.with_suffix(".bak"))
        name.write_bytes(b"external\n")
        assert u.PostMessageW(win, 0x1c, 1, 0)  # WM_ACTIVATEAPP
        prompt(6)
        wait_for(lambda: caption() == title)
        send(win, 0x102, ord("!"))
        command(2)
        wait_for(lambda: caption() == title)
        assert name.read_bytes() == b"!external\n"
        command(NEW)
        wait_for(lambda: caption().startswith("未命名"))
        send(win, 0x102, ord("新"))
        assert u.PostMessageW(win, 0x111, NEW, 0)
        prompt(2)  # IDCANCEL
        assert caption().startswith("* ")
        assert u.PostMessageW(win, 0x10, 0, 0)
        prompt(7)  # IDNO
        assert app.wait(10) == 0
        ini = (folder / "gigapad.ini").read_text("utf8")
        assert "Theme=2" in ini and name.name in ini
        print("GUI replacement focus, F3, undo/redo, replace all, external reload, new-file guard and INI passed")
    finally:
        if app.poll() is None:
            app.terminate()
            app.wait(10)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir="\\\\?\\" + str(root / "build")) as temp:
        folder = Path(temp)
        if "--gui" not in sys.argv:
            subprocess.run([root / "build/test_stage5.exe", folder], check=True)
        (folder / "app").mkdir()
        gui(folder / "app")
