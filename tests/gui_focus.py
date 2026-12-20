"""Reproduce a delayed parent WM_CHAR across a switch to the search edit."""
import ctypes as c
from ctypes import wintypes as w
from pathlib import Path
import subprocess
import tempfile
from gui_stage3 import sample_text, root, u, wait_for, CSV, GO, FIND, CLOSE

def exercise(path):
    original = sample_text()
    path.write_bytes(original.encode())
    title = path.name + '  —  GigaPad'
    app = subprocess.Popen([root/'build/gigapad.exe',path])
    try:
        win = wait_for(lambda: u.FindWindowW('GigaPadEditor', title))
        pid = w.DWORD()
        u.GetWindowThreadProcessId(win,c.byref(pid))
        assert pid.value == app.pid
        wait_for(lambda: u.GetPropW(win,'GigaPad.OpenUs'))

        def send(hwnd,msg,a=0,b=0):
            out = c.c_size_t()
            if not u.SendMessageTimeoutW(hwnd,msg,a,b,2,5000,c.byref(out)):
                raise c.WinError(c.get_last_error())

        def caption():
            text = c.create_unicode_buffer(256)
            u.GetWindowTextW(win,text,256)
            return text.value

        def field():
            return u.GetDlgItem(win,101)

        send(win,0x111,CSV)
        send(win,0x111,GO)
        value=c.create_unicode_buffer('360')
        send(field(),0xc,0,c.addressof(value))
        send(win,0x111,14)  # go
        wait_for(lambda: not field())
        assert caption()==title
        # Posted events in FIFO order: the command gives focus to EDIT, then
        # the parent receives text addressed to its previous input context.
        assert u.PostMessageW(win,0x111,FIND,0)
        assert u.PostMessageW(win,0x102,ord('改'),0)
        # A new line bar (21-character limit) is a FIFO marker after WM_CHAR.
        assert u.PostMessageW(win,0x111,GO,0)
        u.SendMessageW.argtypes=[w.HWND,w.UINT,w.WPARAM,w.LPARAM]
        wait_for(lambda: field() and u.SendMessageW(field(),0xd5,0,0)==21)
        send(win,0x111,CLOSE)
        clean = caption()==title
        print('clean before save:',clean,flush=True)
        # Always make one intentional edit, save and compare the whole file.
        send(win,0x102,ord('新'))
        assert caption().startswith('*')
        send(win,0x111,2)
        wait_for(lambda: caption()==title)
        send(win,0x10)
        assert app.wait(10)==0
        old=original.encode()
        before=len(''.join(original.splitlines(True)[:359]).encode())
        actual=path.read_bytes()
        want=old[:before]+'新'.encode()+old[before:]
        print('original',len(old),'expected',len(want),'actual',len(actual),
              'line 360:',repr(actual.splitlines()[359][:20]),flush=True)
        assert actual==want and clean
    finally:
        if app.poll() is None:
            app.terminate()
            app.wait(10)

if __name__=='__main__':
    with tempfile.TemporaryDirectory(dir=root/'build') as tmp:
        exercise(Path(tmp)/'focus-regression.csv')
