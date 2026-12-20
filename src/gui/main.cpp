#include "window.hpp"
#include "../../resources/resource.h"
#include <windowsx.h>
#include <shellapi.h>
#include <imm.h>
#include <objbase.h>

namespace gp::ui {
namespace {
constexpr int range=1000000000;
int scrollRange(Offset last) { return int(std::min<Offset>(last,range)); }
int thumb(Offset pos,Offset last) {
    return last<=range ? int(pos) : int(std::llround(double(pos)/double(last)*range));
}
Offset fromThumb(int value,Offset last) {
    if (value<=0) return 0;
    if (value>=scrollRange(last)) return last;
    return last<=range ? Offset(value) : Offset(std::llround(double(last)*value/range));
}
void error(HWND w,const std::exception& e) {
    std::wstring s=L"操作未完成。请检查文件权限、编码及输入内容。\n\n";
    try { s+=decode(e.what(),Encoding::utf8); } catch (...) { s+=L"Windows API error"; }
    MessageBoxW(w,s.c_str(),L"GigaPad",MB_ICONERROR);
}
}

void Window::invalidate(bool follow) {
    reveal|=follow;
    InvalidateRect(hwnd,nullptr,FALSE);
}

void Window::scrollbars() {
    int span=scrollRange(lastTop());
    UINT length=lastTop()>range ? std::max(1u,UINT(double(page())*range/lastTop())) : page();
    UINT flags=SIF_RANGE|SIF_PAGE|SIF_POS|SIF_DISABLENOSCROLL;
    SCROLLINFO v{sizeof(v),flags,0,span+int(length)-1,length,thumb(top,lastTop()),0};
    SetScrollInfo(hwnd,SB_VERT,&v,TRUE);
    SCROLLINFO h{sizeof(h),flags,0,std::max(0,int(extent)-1),UINT(contentWidth()),int(horizontal),0};
    SetScrollInfo(hwnd,SB_HORZ,&h,TRUE);
}

void Window::scrollTo(Offset n) {
    pendingEnd=reveal=false;
    top=std::min(n,lastTop());
    invalidate();
}

void Window::scroll(int bar,int command) {
    SCROLLINFO si{sizeof(si),SIF_TRACKPOS,0,0,0,0,0};
    GetScrollInfo(hwnd,bar,&si);
    bool vert=bar==SB_VERT;
    Offset at=vert ? top : Offset(horizontal);
    Offset end=vert ? lastTop() : Offset(std::max(0.f,extent-contentWidth()));
    Offset unit=vert ? 1 : 30, jump=vert ? page() : Offset(contentWidth());
    switch (command) {
    case SB_LINEUP: at-=std::min(at,unit); break;
    case SB_LINEDOWN: at+=unit; break;
    case SB_PAGEUP: at-=std::min(at,jump); break;
    case SB_PAGEDOWN: at+=jump; break;
    case SB_TOP: at=0; break;
    case SB_BOTTOM: at=end; break;
    case SB_THUMBPOSITION: case SB_THUMBTRACK:
        at=vert ? fromThumb(si.nTrackPos,end) : Offset(si.nTrackPos);
        break;
    default: return;
    }
    if (vert) scrollTo(at);
    else { horizontal=float(std::min(at,end)); invalidate(); }
}

void Window::setZoom(int value) {
    zoom=std::clamp(value,60,300);
    updateCaret(false);
    setFont();
    invalidate();
}

LRESULT Window::message(UINT msg,WPARAM w,LPARAM l) {
    switch (msg) {
    case WM_CREATE:
        resize();
        resources();
        DragAcceptFiles(hwnd,TRUE);
        SetTimer(hwnd,1,80,nullptr);
        return 0;
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize={LONG(760*scale),LONG(320*scale)};
        return 0;
    case WM_SIZE: resize(); return 0;
    case WM_DPICHANGED: {
        auto r=reinterpret_cast<RECT*>(l);
        updateCaret(false);
        SetWindowPos(hwnd,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,
                     SWP_NOZORDER|SWP_NOACTIVATE);
        resize();
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd,&ps);
        try { paint(); }
        catch (...) {
            discard();
            EndPaint(hwnd,&ps);
            throw;
        }
        EndPaint(hwnd,&ps);
        return 0;
    }
    case WM_ACTIVATEAPP:
        if (w && !checking && editor && !saving) PostMessageW(hwnd,WM_APP+2,0,0);
        break;
    case WM_APP+2: checkExternal(); return 0;
    case WM_SETTINGCHANGE:
        if (!settings.theme) theme();
        return 0;
    case WM_CTLCOLOREDIT:
        if (dark && (HWND(l)==field || HWND(l)==replacement)) {
            HDC dc=HDC(w);
            SetTextColor(dc,RGB(228,235,245));
            SetBkColor(dc,RGB(16,25,35));
            SetDCBrushColor(dc,RGB(16,25,35));
            return LRESULT(GetStockObject(DC_BRUSH));
        }
        break;
    case WM_CONTEXTMENU:
        if (HWND(w)==hwnd) { context({GET_X_LPARAM(l),GET_Y_LPARAM(l)}); return 0; }
        break;
    case WM_SYSKEYDOWN:
        if (editor && !csv && !saving && !fieldOwnsInput() && (l&(1L<<29)) &&
            GetKeyState(VK_SHIFT)<0 && w>=VK_LEFT && w<=VK_DOWN) {
            editor->extendBox(UINT(w)); invalidate(true); return 0;
        }
        break;
    case WM_SETFOCUS: focused=true; invalidate(); return 0;
    case WM_KILLFOCUS: high=0; focused=false; updateCaret(false); return 0;
    case WM_TIMER:
        if (saving && saveReady.load()) { finishSave(); return 0; }
        if (saving) invalidate();
        if (!notice.empty() && GetTickCount64()>=noticeUntil) { notice.clear(); invalidate(); }
        if (saving || !editor) return 0;
        if (!sampled && !firstFrame) sampleSeparator();
        if (bar!=Bar::hidden || pendingLine) poll();
        if (lastProgress!=editor->doc.indexed()) {
            lastProgress=editor->doc.indexed();
            invalidate(pendingEnd);
        }
        if (dragging) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(hwnd,&p);
            float y=p.y/scale;
            if (y<toolbar || y>height-status) {
                scrollTo(y<toolbar ? top-std::min<Offset>(top,1) : top+1);
                UpdateWindow(hwnd);
                hit(p.x/scale,std::clamp(y,toolbar,toolbar+(page()-1)*lineHeight()),true);
            }
        }
        return 0;
    case WM_VSCROLL: case WM_HSCROLL:
        if (!saving) scroll(msg==WM_VSCROLL ? SB_VERT : SB_HORZ,LOWORD(w));
        return 0;
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: {
        if (saving) return 0;
        wheel+=GET_WHEEL_DELTA_WPARAM(w);
        int ticks=wheel/WHEEL_DELTA;
        wheel%=WHEEL_DELTA;
        if (!ticks) return 0;
        if (w&MK_CONTROL) setZoom(zoom+ticks*10);
        else if (msg==WM_MOUSEHWHEEL || (w&MK_SHIFT)) {
            horizontal=std::max(0.f,horizontal+ticks*(msg==WM_MOUSEHWHEEL?60.f:-60.f));
            invalidate();
        } else {
            UINT step=3;
            SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&step,0);
            Offset delta=Offset(std::abs(ticks))*(step==WHEEL_PAGESCROLL?page():step);
            scrollTo(ticks<0 ? top+delta : top-std::min(delta,top));
        }
        return 0;
    }
    case WM_LBUTTONDOWN: case WM_MOUSEMOVE: {
        if (saving) return 0;
        float x=GET_X_LPARAM(l)/scale,y=GET_Y_LPARAM(l)/scale;
        Action b=buttonAt(x,y);
        if (msg==WM_LBUTTONDOWN) {
            if (b!=none) { invoke(b); return 0; }
            SetFocus(hwnd);
            if (csv) selectCell(x,y);
            if (editor && !csv && y>=toolbar && y<height-status) {
                pendingEnd=false;
                UpdateWindow(hwnd);
                columnDrag=GetKeyState(VK_MENU)<0;
                editor->box.reset();
                hit(x,y,w&MK_SHIFT);
                dragging=true;
                SetCapture(hwnd);
            }
        } else if (dragging && y>=toolbar && y<height-status) hit(x,y,true);
        else if (hover!=b) {
            hover=b;
            TRACKMOUSEEVENT event{sizeof(event),TME_LEAVE,hwnd,0};
            TrackMouseEvent(&event);
            invalidate();
        }
        return 0;
    }
    case WM_LBUTTONUP: if (dragging) ReleaseCapture(); return 0;
    case WM_CAPTURECHANGED: dragging=columnDrag=false; return 0;
    case WM_MOUSELEAVE: hover=none; invalidate(); return 0;
    case WM_SETCURSOR:
        if (LOWORD(l)==HTCLIENT) {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(hwnd,&pt);
            auto x=pt.x/scale,y=pt.y/scale;
            auto c=saving ? IDC_WAIT : buttonAt(x,y)!=none ? IDC_HAND :
                editor && !csv && x>=gutter && y>=toolbar && y<height-status ? IDC_IBEAM : IDC_ARROW;
            SetCursor(LoadCursorW(nullptr,c));
            return TRUE;
        }
        break;
    case WM_DROPFILES: {
        auto drop=reinterpret_cast<HDROP>(w);
        UINT n=DragQueryFileW(drop,0,nullptr,0);
        std::wstring path(n+1,0);
        DragQueryFileW(drop,0,path.data(),n+1);
        DragFinish(drop);
        path.resize(n);
        if (n) request(std::move(path));
        return 0;
    }
    case WM_COMMAND:
        if (saving) return 0;
        if (field && HWND(l)==field && HIWORD(w)==EN_CHANGE) fieldChanged();
        else if (replacement && HWND(l)==replacement && HIWORD(w)==EN_CHANGE) {
            std::wstring next(GetWindowTextLengthW(replacement)+1,0);
            next.resize(GetWindowTextW(replacement,next.data(),int(next.size())));
            replaceText=std::move(next);
        } else if (!l && editor && LOWORD(w)>=openFile && LOWORD(w)<=exportFirst+4) invoke(Action(LOWORD(w)));
        return 0;
    case WM_KEYDOWN:
        if (!fieldOwnsInput()) key(UINT(w));
        return 0;
    case WM_CHAR:
        if (!editor || saving || csv || fieldOwnsInput()) return 0;
        if (locked && (w==L'\r' || w==L'\t' || w>=32)) { blocked(); return 0; }
        if (w>=0xd800 && w<=0xdbff) { high=wchar_t(w); return 0; }
        if (high) {
            wchar_t pair[]={high,wchar_t(w)};
            high=0;
            if (w>=0xdc00 && w<=0xdfff) { input({pair,2}); return 0; }
        }
        if (w==L'\r') input(editor->newline);
        else if (w==L'\t' || (w>=32 && w!=127)) input(std::wstring(1,wchar_t(w)));
        return 0;
    case WM_IME_STARTCOMPOSITION:
        if (fieldOwnsInput() || csv || saving || blocked()) return 0;
        positionIme();
        break;
    case WM_IME_COMPOSITION:
        if (!editor || saving || csv || fieldOwnsInput() || blocked()) return 0;
        positionIme();
        if (l&GCS_RESULTSTR) {
            HIMC ic=ImmGetContext(hwnd);
            if (!ic) break;
            LONG n=ImmGetCompositionStringW(ic,GCS_RESULTSTR,nullptr,0);
            std::wstring s(n>0 ? size_t(n)/2 : 0,0);
            if (n>0 && !(n%2)) n=ImmGetCompositionStringW(ic,GCS_RESULTSTR,s.data(),n);
            ImmReleaseContext(hwnd,ic);
            if (n>0 && size_t(n)==s.size()*2) input(s);
            return 0;
        }
        break;
    case savedMessage: finishSave(); return 0;
    case WM_CLOSE: request({}); return 0;
    case WM_QUERYENDSESSION: return !saving && !dirty();
    case WM_DESTROY: {
        search.reset();
        WINDOWPLACEMENT place{};
        place.length=sizeof(place);
        if (GetWindowPlacement(hwnd,&place)) {
            settings.zoom=zoom;
            settings.rect=place.rcNormalPosition;
            settings.maximized=place.showCmd==SW_SHOWMAXIMIZED || (place.flags&WPF_RESTORETOMAXIMIZED);
            try { settings.store(); } catch (...) {}
        }
        if (fieldFont) DeleteObject(fieldFont);
        RemovePropW(hwnd,L"GigaPad.OpenUs");
        KillTimer(hwnd,1);
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

LRESULT CALLBACK procedure(HWND hwnd,UINT msg,WPARAM w,LPARAM l) {
    auto app=reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if (msg==WM_NCCREATE) {
        app=static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        app->hwnd=hwnd;
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,LONG_PTR(app));
    }
    if (!app) return DefWindowProcW(hwnd,msg,w,l);
    try { return app->message(msg,w,l); }
    catch (const std::exception& e) {
        static bool reporting=false;
        if (!reporting) {
            reporting=true;
            error(hwnd,e);
            reporting=false;
        }
        return msg==WM_CREATE ? -1 : 0;
    }
}

int run(HINSTANCE instance,int show) {
    WNDCLASSEXW wc{};
    wc.cbSize=sizeof(wc);
    wc.style=CS_HREDRAW|CS_VREDRAW;
    wc.lpfnWndProc=procedure;
    wc.hInstance=instance;
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    auto icon=[&](int metric) {
        auto size=GetSystemMetrics(metric);
        return static_cast<HICON>(LoadImageW(instance,MAKEINTRESOURCEW(IDI_GIGAPAD),
                                            IMAGE_ICON,size,size,LR_SHARED));
    };
    wc.hIcon=icon(SM_CXICON);
    wc.hIconSm=icon(SM_CXSMICON);
    wc.lpszClassName=L"GigaPadEditor";
    if (!RegisterClassExW(&wc)) winError("RegisterClassExW");
    Window app;
    app.settings.load();
    app.zoom=app.settings.zoom;
    app.dark=useDark(app.settings.theme);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
    int dpi=dpiFor();
    auto r=app.settings.rect;
    bool restore=r.right>r.left && r.bottom>r.top && MonitorFromRect(&r,MONITOR_DEFAULTTONULL);
    auto hwnd=CreateWindowExW(WS_EX_ACCEPTFILES,wc.lpszClassName,L"GigaPad",
              WS_OVERLAPPEDWINDOW|WS_VSCROLL|WS_HSCROLL|WS_CLIPCHILDREN,restore?r.left:CW_USEDEFAULT,restore?r.top:CW_USEDEFAULT,
              restore?r.right-r.left:std::min<int>(work.right-work.left,MulDiv(960,dpi,96)),
              restore?r.bottom-r.top:std::min<int>(work.bottom-work.top,MulDiv(680,dpi,96)),
              nullptr,nullptr,instance,&app);
    if (!hwnd) return 1;
    darkTitle(hwnd,app.dark);
    int argc=0;
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if (argv && argc>=2) {
        bool ro=false;
        std::wstring path;
        for (int i=1;i<argc;++i) {
            std::wstring_view arg=argv[i];
            if (arg==L"-r" || arg==L"--read-only") ro=true;
            else if (path.empty()) path=arg;
        }
        try {
            app.load(path);
            if (ro) { app.locked=true; app.title(); }
        }
        catch (const std::exception& e) { error(hwnd,e); }
    }
    if (argv) LocalFree(argv);
    if (!app.editor) app.load({});
    ShowWindow(hwnd,app.settings.maximized && (show==SW_SHOWNORMAL || show==SW_SHOWDEFAULT)?SW_SHOWMAXIMIZED:show);
    UpdateWindow(hwnd);
    MSG msg{};
    while (GetMessageW(&msg,nullptr,0,0)>0) {
        if (app.field && (msg.hwnd==app.field || msg.hwnd==app.replacement) && msg.message==WM_KEYDOWN &&
            msg.wParam!=VK_PROCESSKEY) {
            Action action=none;
            if (msg.wParam==VK_TAB && app.replacement) {
                SetFocus(msg.hwnd==app.field?app.replacement:app.field);
                continue;
            }
            if (msg.wParam==VK_ESCAPE) action=closeBar;
            if (msg.wParam==VK_RETURN || msg.wParam==VK_F3)
                action=GetKeyState(VK_SHIFT)<0 ? previousHit : nextHit;
            if (msg.wParam==VK_RETURN && msg.hwnd==app.replacement) action=replaceOne;
            if (GetKeyState(VK_CONTROL)<0) {
                if (msg.wParam=='R' && GetKeyState(VK_SHIFT)<0) action=toggleLock;
                if (msg.wParam=='H') action=findReplace;
                if (msg.wParam=='S') action=GetKeyState(VK_SHIFT)<0?saveAs:saveFile;
                if (msg.wParam=='O') action=openFile;
                if (msg.wParam=='N') action=newFile;
                if (msg.wParam=='F') action=findText;
                if (msg.wParam=='G') action=goLine;
                if (msg.wParam=='C' && GetKeyState(VK_SHIFT)<0) action=toggleCsv;
                if (msg.wParam=='A') { SendMessageW(msg.hwnd,EM_SETSEL,0,-1); continue; }
            }
            if (action!=none) { SendMessageW(hwnd,WM_COMMAND,action,0); continue; }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return int(msg.wParam);
}
}

int WINAPI wWinMain(HINSTANCE h,HINSTANCE,PWSTR,int show) {
    gp::ui::enableDpi();
    HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    int result=1;
    try { result=gp::ui::run(h,show); }
    catch (const std::exception& e) { gp::ui::error(nullptr,e); }
    if (SUCCEEDED(hr)) CoUninitialize();
    return result;
}
