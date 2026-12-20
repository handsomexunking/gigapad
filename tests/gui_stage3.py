"""Exercise only a disposable GigaPad instance. Optional --capture needs Pillow."""
import ctypes as c
from ctypes import wintypes as w
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from gui_smoke import root, u, wait_for, peak

u.GetDlgItem.argtypes = [w.HWND, c.c_int]
u.GetDlgItem.restype = w.HWND
u.SetWindowTextW.argtypes = [w.HWND, w.LPCWSTR]
CSV, FIND, GO, CASE, REGEX, PREV, NEXT, CLOSE = range(8, 16)


def sample_text():
    rows = ['编号,城市,商品名称,订单号,备注,数量,状态']
    for n in range(1, 1201):
        city = ['上海', 'Guangzhou', '杭州', '北京'][n % 4]
        token = {120: 'Token', 480: 'TOKEN', 810: 'item-721'}.get(n, '产品')
        rows.append(f'{n},{city},"{token}, ""蓝色""",GP-{n:06d},,25,已完成')
    return '\r\n'.join(rows) + '\r\n'


def exercise(path, encoding, large=False):
    original = sample_text()
    if large:
        subprocess.run([sys.executable,root / 'scripts/gen_test_csv.py',path,
                        '--encoding',encoding,'--direct'], check=True)
    else:
        path.write_bytes(original.encode(encoding))
    expected = path.name + '  —  GigaPad'
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 4  # SW_SHOWNOACTIVATE
    app = subprocess.Popen([root / 'build/gigapad.exe', path], cwd=root, startupinfo=startup)
    try:
        win = wait_for(lambda: u.FindWindowW("GigaPadEditor", expected))
        pid = w.DWORD()
        u.GetWindowThreadProcessId(win, c.byref(pid))
        assert pid.value == app.pid
        wait_for(lambda: u.GetPropW(win, 'GigaPad.OpenUs'))

        def send(msg, a=0, b=0):
            result = c.c_size_t()
            if not u.SendMessageTimeoutW(win, msg, a, b, 2, 5000, c.byref(result)):
                raise c.WinError(c.get_last_error())
            return result.value

        def command(action):
            send(0x111, action)

        def caption():
            s = c.create_unicode_buffer(1024)
            u.GetWindowTextW(win, s, 1024)
            return s.value

        def field():
            return u.GetDlgItem(win, 101)

        def type_text(text):
            assert field()
            data = c.create_unicode_buffer(text)
            out = c.c_size_t()
            assert u.SendMessageTimeoutW(field(), 0xC, 0, c.addressof(data), 2, 5000, c.byref(out))
            assert out.value

        def enter():
            assert u.PostMessageW(field(), 0x100, 13, 0)

        def capture(name):
            if '--capture' in sys.argv and encoding=='utf-8':
                from PIL import ImageGrab
                time.sleep(.25)
                ImageGrab.grab(window=win).save(root / 'build' / (name + '.png'))

        def near(n):
            return n-60 <= u.GetScrollPos(win,1) <= n

        def selected(text):
            start = len(original[:original.index(text)].encode(encoding))
            end = start + len(text.encode(encoding))
            return (u.GetPropW(field(), "GigaPad.MatchStartPlusOne") == start + 1
                    and u.GetPropW(field(), "GigaPad.MatchEnd") == end)

        if large:
            command(CSV)
            command(GO)
            type_text('20000000')
            enter()
            time.sleep(.1)
            assert field() and caption()==expected  # index not ready yet
            wait_for(lambda: not field() and near(20000000), 60)
            command(FIND)
            type_text('sample')
            enter()
            wait_for(lambda: near(1), 5)
            time.sleep(.2)
            assert u.PostMessageW(field(),0x100,27,0)
            wait_for(lambda: not field(), 5)
            assert caption()==expected
            print(encoding, '2 GiB pending jump to 20,000,000, search and cancel; peak WS',peak(app))
            send(0x10)
            assert app.wait(10)==0
            return

        command(CSV)
        send(0x102, ord('改'))
        send(0x100, 0x2e)
        assert caption()==expected
        command(GO)
        type_text('18446744073709551616')
        enter()
        time.sleep(.12)
        assert field()
        type_text('360')
        enter()
        wait_for(lambda: not field() and near(360))
        assert caption()==expected
        capture('grid')
        command(FIND)
        type_text('token')
        enter()
        wait_for(lambda: near(120))
        wait_for(lambda: selected("Token"))
        assert caption()==expected
        enter()
        wait_for(lambda: near(480))
        wait_for(lambda: selected("TOKEN"))
        assert caption()==expected
        capture('find')
        command(PREV)
        wait_for(lambda: near(120))
        wait_for(lambda: selected("Token"))
        command(CASE)
        type_text('TOKEN')
        enter()
        wait_for(lambda: near(480))
        wait_for(lambda: selected("TOKEN"))
        command(REGEX)
        type_text(r'item-\d+')
        enter()
        wait_for(lambda: near(810))
        wait_for(lambda: selected("item-721"))
        assert caption()==expected
        assert u.PostMessageW(field(),0x100,27,0)
        wait_for(lambda: not field())
        assert caption()==expected
        send(0x102,ord('新'))
        assert caption().startswith('* ')
        command(2)
        wait_for(lambda: caption()==expected)
        send(0x10)
        assert app.wait(10)==0
        actual = path.read_bytes()
        wanted = original.replace('item-721','新').encode(encoding)
        if actual != wanted:
            print(len(actual),len(wanted))
            for i,(a,b) in enumerate(zip(actual.splitlines(),wanted.splitlines())):
                if a!=b:
                    print(i,a,b)
                    if i>10:
                        break
        assert path.read_bytes()==original.replace('item-721','新').encode(encoding)
        print(encoding,'CSV read-only, jump, search navigation, case, regex, Esc, replacement passed')
    finally:
        if app.poll() is None:
            app.terminate()
            app.wait(10)


if __name__=='__main__':
    with tempfile.TemporaryDirectory(dir=root / 'build') as tmp:
        for enc in ['utf-8','gbk']:
            exercise(Path(tmp) / ('stage3-' + enc + '.csv'), enc)
        if '--large' in sys.argv:
            exercise(Path(tmp) / 'stage3-large.csv', 'utf-8', True)
