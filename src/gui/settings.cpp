#include "settings.hpp"
#include <algorithm>
#include <cwchar>

namespace gp::ui {
namespace {
template<class T> T userProc(const char* name) {
    return reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"),name)));
}
bool writable(const std::wstring& file) {
    auto flags=GetFileAttributesW(file.c_str());
    if (flags!=INVALID_FILE_ATTRIBUTES && (flags&FILE_ATTRIBUTE_READONLY)) return false;
    auto probe=file+L"."+std::to_wstring(GetCurrentProcessId())+L".probe";
    auto h=CreateFileW(probe.c_str(),GENERIC_WRITE|DELETE,FILE_SHARE_DELETE,nullptr,CREATE_NEW,
                       FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    if (h==INVALID_HANDLE_VALUE) return GetLastError()!=ERROR_ACCESS_DENIED &&
        GetLastError()!=ERROR_WRITE_PROTECT && GetLastError()!=ERROR_PRIVILEGE_NOT_HELD;
    CloseHandle(h);
    return true;
}
}

void enableDpi() {
    auto pm=userProc<BOOL(WINAPI*)(HANDLE)>("SetProcessDpiAwarenessContext");
    if (pm && pm(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) return;
    if (auto old=userProc<BOOL(WINAPI*)()>("SetProcessDPIAware")) old();
}

UINT dpiFor(HWND hwnd) {
    static auto window=userProc<UINT(WINAPI*)(HWND)>("GetDpiForWindow");
    static auto system=userProc<UINT(WINAPI*)()>("GetDpiForSystem");
    if (hwnd && window) return window(hwnd);
    if (system) return system();
    auto dc=GetDC(nullptr);
    int dpi=dc?GetDeviceCaps(dc,LOGPIXELSX):96;
    if (dc) ReleaseDC(nullptr,dc);
    return dpi>0?dpi:96;
}
bool useDark(int theme) {
    if (theme) return theme==2;
    DWORD light=1,bytes=sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&bytes);
    return !light;
}
void darkTitle(HWND hwnd,bool dark) {
    wchar_t sys[MAX_PATH]{};
    auto n=GetSystemDirectoryW(sys,MAX_PATH);
    if (!n || n>=MAX_PATH) return;
    auto dll=LoadLibraryW((std::wstring(sys)+L"\\dwmapi.dll").c_str());
    if (!dll) return;
    using Setter=HRESULT(WINAPI*)(HWND,DWORD,LPCVOID,DWORD);
    auto set=reinterpret_cast<Setter>(reinterpret_cast<void*>(GetProcAddress(dll,"DwmSetWindowAttribute")));
    BOOL value=dark;
    if (set && FAILED(set(hwnd,20,&value,sizeof(value)))) set(hwnd,19,&value,sizeof(value));
    FreeLibrary(dll);
}
void Settings::remember(const std::wstring& path) {
    if (path.empty()) return;
    std::erase_if(recent,[&](auto& s){return !_wcsicmp(s.c_str(),path.c_str());});
    recent.insert(recent.begin(),path);
    if (recent.size()>10) recent.resize(10);
}
void Settings::load(std::wstring directory,std::wstring roaming) {
    std::wstring buf(32768,0);
    if (directory.empty()) {
        DWORD n=GetModuleFileNameW(nullptr,buf.data(),DWORD(buf.size()));
        if (!n || n>=buf.size()) return;
        directory=buf.substr(0,buf.rfind(L'\\',n));
    }
    file=absolutePath(directory+L"\\gigapad.ini");
    if (!writable(file)) {
        if (roaming.empty()) {
            DWORD n=GetEnvironmentVariableW(L"APPDATA",buf.data(),DWORD(buf.size()));
            if (!n || n>=buf.size()) { file.clear(); return; }
            roaming=buf.substr(0,n);
        }
        auto dir=absolutePath(roaming+L"\\GigaPad");
        CreateDirectoryW(dir.c_str(),nullptr);
        file=dir+L"\\gigapad.ini";
    }
    auto h=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,
                       OPEN_EXISTING,0,nullptr);
    if (h==INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(h,&length) || length.QuadPart<=0 || length.QuadPart>2*1024*1024) {
        CloseHandle(h); return;
    }
    std::string bytes(size_t(length.QuadPart),0);
    DWORD got=0;
    bool ok=ReadFile(h,bytes.data(),DWORD(bytes.size()),&got,nullptr);
    CloseHandle(h);
    if (!ok || got!=bytes.size()) return;
    std::wstring text;
    try { text=decode(bytes,Encoding::utf8); } catch (...) { return; }
    recent.clear();
    for (size_t pos=0;pos<text.size();) {
        auto end=text.find(L'\n',pos);
        auto line=text.substr(pos,end-pos);
        if (!line.empty() && line.back()==L'\r') line.pop_back();
        if (line.starts_with(L"Zoom=")) zoom=std::clamp(_wtoi(line.c_str()+5),60,300);
        if (line.starts_with(L"Theme=")) theme=std::clamp(_wtoi(line.c_str()+6),0,2);
        if (line.starts_with(L"Maximized=")) maximized=line==L"Maximized=1";
        if (line.starts_with(L"Window=")) {
            RECT r{};
            if (swscanf(line.c_str()+7,L"%ld,%ld,%ld,%ld",&r.left,&r.top,&r.right,&r.bottom)==4 &&
                r.left>=-100000 && r.top>=-100000 && r.right<=100000 && r.bottom<=100000 &&
                r.right>r.left && r.bottom>r.top) rect=r;
        }
        if (line.starts_with(L"File") && recent.size()<10) {
            auto eq=line.find(L'=');
            if (eq!=line.npos && eq+1<line.size()) recent.push_back(line.substr(eq+1));
        }
        if (end==text.npos) break;
        pos=end+1;
    }
}
void Settings::store() const {
    if (file.empty()) return;
    using std::to_wstring;
    auto text=L"[GigaPad]\r\nZoom="+to_wstring(zoom)+L"\r\nTheme="+to_wstring(theme)+
        L"\r\nMaximized="+to_wstring(maximized)+L"\r\nWindow="+to_wstring(rect.left)+L","+
        to_wstring(rect.top)+L","+to_wstring(rect.right)+L","+to_wstring(rect.bottom)+L"\r\n[Recent]\r\n";
    for (size_t i=0;i<recent.size();++i)
        text+=L"File"+to_wstring(i)+L"="+recent[i]+L"\r\n";
    auto data=encode(text,Encoding::utf8);
    auto tmp=file+L"."+to_wstring(GetCurrentProcessId())+L".tmp";
    auto h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr);
    if (h==INVALID_HANDLE_VALUE) return;
    DWORD n=0;
    bool ok=WriteFile(h,data.data(),DWORD(data.size()),&n,nullptr) && n==data.size();
    CloseHandle(h);
    if (!ok || !MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING)) DeleteFileW(tmp.c_str());
}
}
