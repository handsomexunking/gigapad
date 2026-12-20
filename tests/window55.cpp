// Test production message dispatch with a private clipboard and keyboard state.
// Never send input to a different process or switch the interactive desktop.
#include "gui/window.hpp"
#include <cstdio>
#include <cwchar>
#include <commdlg.h>
#include <objbase.h>

using namespace gp;
using namespace gp::ui;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(std::to_string(__LINE__)+": " #x); } while (0)

namespace {
HWND owner=nullptr;
std::wstring target;
bool accepted=false;
BOOL CALLBACK filename(HWND ctrl,LPARAM param) {
    wchar_t cls[32]{};
    GetClassNameW(ctrl,cls,32);
    if (!_wcsicmp(cls,L"Edit") && IsWindowVisible(ctrl)) {
        *reinterpret_cast<HWND*>(param)=ctrl;
        return FALSE;
    }
    return TRUE;
}
void CALLBACK dialog(HWND,UINT,UINT_PTR,DWORD) {
    auto pop=GetWindow(owner,GW_ENABLEDPOPUP);
    if (!pop || pop==owner || IsWindowEnabled(owner)) return;
    DWORD pid{};
    GetWindowThreadProcessId(pop,&pid);
    if (pid!=GetCurrentProcessId()) return;
    if (GetDlgItem(pop,IDYES)) {
        PostMessageW(pop,WM_COMMAND,IDYES,0);
        return;
    }
    if (accepted) return;
    HWND edit{};
    EnumChildWindows(pop,filename,LPARAM(&edit));
    if (edit && SetWindowTextW(edit,target.c_str())) {
        accepted=true;
        PostMessageW(pop,WM_COMMAND,IDOK,0);
    }
}
std::string disk(const std::wstring& path) {
    Document d(path);
    return d.table().read(0,d.size());
}
void privateStation() {
    // No access to the interactive station's clipboard is needed.
    auto station=CreateWindowStationW(nullptr,0,WINSTA_ACCESSCLIPBOARD|WINSTA_CREATEDESKTOP|
        WINSTA_READATTRIBUTES|WINSTA_WRITEATTRIBUTES|WINSTA_ENUMDESKTOPS,nullptr);
    CHECK(station && SetProcessWindowStation(station));
    auto desktop=CreateDesktopW(L"GigaPadTests",nullptr,nullptr,0,
        DESKTOP_CREATEWINDOW|DESKTOP_CREATEMENU|DESKTOP_READOBJECTS|DESKTOP_WRITEOBJECTS,nullptr);
    CHECK(desktop && SetThreadDesktop(desktop));
}

void run(const std::wstring& dir,bool privateClipboard) {
    if (privateClipboard) privateStation();
    CHECK(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)));
    owner=CreateWindowExW(0,L"STATIC",L"Testing",WS_OVERLAPPEDWINDOW,0,0,940,600,
                          nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    CHECK(owner);
    Window w;
    w.hwnd=owner;
    w.width=940;
    w.height=600;
    auto path=dir+L"\\sample.csv";
    w.load(path);
    auto& e=*w.editor;
    auto text=[&]{return e.doc.table().read(0,e.doc.size());};
    auto original=text();
    auto keys=[](bool ctrl,bool shift) {
        BYTE k[256]{};
        k[VK_CONTROL]=ctrl?128:0;
        k[VK_SHIFT]=shift?128:0;
        CHECK(SetKeyboardState(k));
    };
    auto key=[&](UINT k,bool ctrl=true,bool shift=false) {
        keys(ctrl,shift);
        w.message(WM_KEYDOWN,k,0);
        keys(false,false);
    };
    auto finish=[&]{
        CHECK(w.saving);
        auto until=GetTickCount64()+5000;
        while (!w.saveReady && GetTickCount64()<until) Sleep(1);
        CHECK(w.saveReady);
        w.finishSave();
        CHECK(w.committed && !w.saving);
    };
    CHECK(!w.locked && e.newline==L"\n");
    key('R',true,true);
    CHECK(w.locked);
    if (privateClipboard) {
        key('A'); key('C');
        CHECK(OpenClipboard(owner));
        auto clip=GetClipboardData(CF_UNICODETEXT);
        CHECK(clip);
        auto value=static_cast<const wchar_t*>(GlobalLock(clip));
        CHECK(value && encode(value,Encoding::utf8)==original);
        GlobalUnlock(clip);
        CloseClipboard();
        w.clipboard(L"a\r\nb\r\n");
        key('X'); key('V'); key('S'); key('H'); key('Z'); key('Y');
        CHECK(!w.replacement && !w.saving);
        w.message(WM_CHAR,L'改',0);
        w.message(WM_CHAR,L'\t',0);
        w.message(WM_CHAR,L'\r',0);
        w.message(WM_IME_COMPOSITION,0,0x800);
        key(VK_DELETE,false); key(VK_BACK,false);
        e.place(e.first());
        keys(false,true);
        w.message(WM_SYSKEYDOWN,VK_DOWN,1L<<29);
        w.message(WM_SYSKEYDOWN,VK_RIGHT,1L<<29);
        keys(false,false);
        CHECK(e.box && e.box->last()==1);
        key(VK_DELETE,false); key('V'); key('X');
        w.message(WM_CHAR,L'z',0);
        for (int action:{int(undoEdit),int(redoEdit),int(pasteText),int(cutText),int(saveFile),
            int(findReplace),int(replaceOne),int(replaceAll),int(saveCRLF),int(convertFirst)})
            w.message(WM_COMMAND,action,0);
        CHECK(!w.saving && !w.dirty() && w.locked && !w.notice.empty());
        CHECK(text()==original && disk(path)==original);
        key('C',true,true);
        CHECK(w.csv);
        w.layoutCsv();
        w.selectCell(w.gutter+2,w.toolbar+w.lineHeight()+2);
        CHECK(w.cell==L"hit");
        key('C');
        CHECK(OpenClipboard(owner));
        clip=GetClipboardData(CF_UNICODETEXT);
        value=static_cast<const wchar_t*>(GlobalLock(clip));
        CHECK(value && std::wstring_view(value)==L"hit");
        GlobalUnlock(clip);
        CloseClipboard();
    }
    key('F');
    CHECK(!w.csv && w.field && w.headerDefault);
    w.query={L"hit",true};
    w.submit(1);
    w.search->wait();
    w.poll();
    CHECK(w.canExport() && w.search->count()==3);
    if (!privateClipboard) {
        target=dir+L"\\filtered.csv";
        CHECK(SetTimer(owner,100,80,dialog));
        w.invoke(exportMatches);
        if (!accepted) std::fprintf(stderr,"Save dialog error %lu\n",CommDlgExtendedError());
        KillTimer(owner,100);
        CHECK(accepted);
        finish();
        CHECK(disk(target)=="id,value\nhit,hit\nhit,c\n");
        CHECK(w.locked && w.canExport() && w.writeState.lines==3);
    }
    w.showBar(Bar::hidden);
    w.jump(3);
    CHECK(e.current()==2 && w.locked);
    key('R',true,true);
    CHECK(!w.locked);
    e.place(e.doc.size());
    w.message(WM_CHAR,L'\r',0);
    if (privateClipboard) {
        w.clipboard(L"a\r\nb\r\n");
        key('V');
        CHECK(text()==original+"\na\nb\n" && text().find('\r')==std::string::npos);
        e.box=Box{1,2,0,0};
        w.clipboard(L"xx\r\nyy");
        key('V');
        CHECK(text().find("xxhit,hit\nyy")!=std::string::npos && text().find('\r')==std::string::npos);
        key('Z');
    }
    auto before=text();
    w.invoke(inputCRLF);
    CHECK(text()==before && e.newline==L"\r\n");
    w.message(WM_CHAR,L'\r',0);
    CHECK(text().find("\r\n")!=std::string::npos);
    key('R',true,true);
    key('Z'); key('S');
    CHECK(w.locked && !w.saving && disk(path)==original);
    if (!privateClipboard) {
        auto snapshot=text();
        target=dir+L"\\copy.csv";
        accepted=false;
        CHECK(SetTimer(owner,101,80,dialog));
        key('S',true,true);
        KillTimer(owner,101);
        CHECK(accepted);
        finish();
        CHECK(disk(target)==snapshot && disk(path)==original && !w.locked);
    }
    DestroyWindow(owner);
    CoUninitialize();
    std::puts(privateClipboard ? "Private clipboard, lock, column edits, LF paste and CSV passed":
                                "Read-only search, Export Matching Lines and Ctrl+Shift+S passed");
}
}
int wmain(int argc,wchar_t** argv) {
    try {
        CHECK(argc==3);
        run(argv[1],std::wstring_view(argv[2])==L"clipboard");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"Window test failed: %s [Win32 %lu]\n",e.what(),GetLastError());
        return 1;
    }
}
