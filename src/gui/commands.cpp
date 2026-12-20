#include "window.hpp"
#include <commdlg.h>
#include <imm.h>
#include <cstring>

namespace gp::ui {
namespace {
struct Clipboard {
    explicit Clipboard(HWND w) { if (!OpenClipboard(w)) winError("OpenClipboard"); }
    ~Clipboard() { CloseClipboard(); }
};
constexpr Offset clipboardLimit=8ull<<20;
}

void Window::title() {
    std::wstring s = editor ? (dirty() ? L"* " : L"")+name+L"  —  GigaPad" : L"GigaPad";
    if (locked) s+=L" [只读]";
    SetWindowTextW(hwnd,s.c_str());
}

void Window::notify(std::wstring text,unsigned ms) {
    notice=std::move(text);
    noticeUntil=GetTickCount64()+ms;
    invalidate();
}
bool Window::blocked() {
    if (!locked) return false;
    notify(attributeLock ? L"系统只读文件，请按 Ctrl+Shift+S 另存为" :
                          L"只读模式已锁定，按 Ctrl+Shift+R 解锁");
    return true;
}
void Window::toggleReadOnly() {
    const auto& path=editor->doc.path();
    auto attr=path.empty()?DWORD(0):GetFileAttributesW(path.c_str());
    attributeLock=attr!=INVALID_FILE_ATTRIBUTES && (attr&FILE_ATTRIBUTE_READONLY);
    if (attributeLock) {
        locked=true;
        blocked();
    } else {
        locked=!locked;
        notice.clear();
    }
    high=0;
    if (locked && replacement) showBar(Bar::find);
    title();
    invalidate();
}

std::wstring Window::destination(bool exporting) {
    std::wstring path(32768,0);
    auto suggestion=name;
    if (exporting) {
        auto dot=suggestion.rfind(L'.');
        if (dot==suggestion.npos) suggestion+=L"-matches.txt";
        else suggestion.insert(dot,L"-matches");
    }
    if (exporting || !editor->doc.path().empty()) suggestion.copy(path.data(),path.size()-1);
    OPENFILENAMEW dialog{};
    dialog.lStructSize=sizeof(dialog);
    dialog.hwndOwner=hwnd;
    dialog.lpstrTitle=exporting?L"导出命中行":L"另存为";
    dialog.lpstrFilter=L"所有文件\0*.*\0文本文件\0*.txt\0CSV\0*.csv\0";
    dialog.lpstrFile=path.data();
    dialog.nMaxFile=DWORD(path.size());
    dialog.Flags=OFN_OVERWRITEPROMPT|OFN_NOCHANGEDIR|OFN_EXPLORER|OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&dialog)) {
        if (auto err=CommDlgExtendedError()) notify(L"无法打开保存对话框，错误码 "+std::to_wstring(err));
        return {};
    }
    path.resize(wcslen(path.c_str()));
    if ((exporting || locked) && editor->doc.isSource(path)) {
        notify(L"无法覆盖当前源文件，请选择其他路径。",5000);
        return {};
    }
    return path;
}

bool Window::canExport() const {
    return search && search->done() && !search->failed() && search->count();
}
void Window::exportLines() {
    if (!canExport()) {
        notify(search && !search->done()?L"正在搜索，请等待完成后再导出。":L"请先搜索并获得命中结果。");
        return;
    }
    int choice=MessageBoxW(hwnd,L"包含首行表头（第 1 行）？\n首行已命中时只导出一次。",
        L"导出命中行",MB_YESNOCANCEL|MB_ICONQUESTION|(headerDefault?MB_DEFBUTTON1:MB_DEFBUTTON2));
    if ((choice!=IDYES && choice!=IDNO) || !canExport()) return;
    Output next;
    next.path=destination(true);
    if (next.path.empty() || !canExport()) return;
    next.exportLines=true;
    next.header=choice==IDYES;
    writeHits=std::move(search);
    next.hits=writeHits.get();
    output=std::move(next);
    exportStart=GetTickCount64();
    startWrite();
}

void Window::load(const std::wstring& path,std::optional<Format> fmt) {
    auto began=Clock::now();
    auto previousTop=top;
    if (fmt && !dirty() && editor && path==editor->doc.path() &&
        fmt->unit()==editor->doc.format().unit() && !editor->doc.changed()) {
        showBar(Bar::hidden);
        editor->doc.reinterpretAs(*fmt,top);
        editor->detectNewline();
        editor->saved();
        editor->place(top?editor->doc.lineStart(top).value_or(editor->first()):editor->first());
        visible.clear();
        cellLine.reset();
        grid.clear();
        sampled=false;
        horizontal=0;
        invalidate();
        return;
    }
    auto next=std::make_unique<Editor>(path,fmt);
    next->doc.viewport(0,60); // validate the opening viewport before releasing the old file
    showBar(Bar::hidden);
    csv=false;
    grid.clear();
    name=path.substr(path.find_last_of(L"\\/")+1);
    if (path.empty()) name=L"未命名";
    bool retainLock=locked && editor && !path.empty() && editor->doc.path()==next->doc.path();
    editor=std::move(next);
    attributeLock=editor->doc.readOnly();
    locked=retainLock || attributeLock;
    notice.clear();
    headerDefault=false;
    if (!_wcsicmp(editor->doc.path().c_str(),settings.file.c_str())) settings.file.clear();
    settings.remember(editor->doc.path());
    sampled=false;
    separator=L',';
    cellLine.reset();
    if (fmt && previousTop) {
        if (!editor->doc.lineStart(previousTop)) pendingLine=previousTop+1;
        top=std::min(previousTop,editor->doc.indexedLines()-1);
        if (top) editor->place(*editor->doc.lineStart(top));
    } else top=0;
    visible.clear();
    horizontal=lastProgress=0;
    pendingEnd=false;
    high=0;
    openMs=0;
    started=began;
    firstFrame=true;
    title();
    invalidate(true);
}

void Window::askOpen() {
    std::wstring path(32768,0);
    OPENFILENAMEW dialog{};
    dialog.lStructSize=sizeof(dialog);
    dialog.hwndOwner=hwnd;
    dialog.lpstrFilter=L"文本和数据文件\0*.txt;*.log;*.csv;*.tsv;*.md;*.json;*.xml\0所有文件\0*.*\0";
    dialog.lpstrFile=path.data();
    dialog.nMaxFile=DWORD(path.size());
    dialog.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_EXPLORER;
    if (GetOpenFileNameW(&dialog)) {
        path.resize(wcslen(path.c_str()));
        request(path);
    }
}

void Window::request(std::wstring path,bool blank,std::optional<Format> fmt) {
    if (saving) { MessageBeep(MB_ICONINFORMATION); return; }
    if (dirty()) {
        auto message=L"保存对“"+name+L"”的修改吗？\n选择“不保存”将丢弃未保存的修改。";
        int answer=MessageBoxW(hwnd,message.c_str(),L"GigaPad",MB_YESNOCANCEL|MB_ICONQUESTION);
        if (answer==IDYES) {
            closing=path.empty() && !blank;
            creating=blank;
            deferredOpen=std::move(path);
            deferredFormat=fmt;
            try { save(locked); }
            catch (...) { closing=creating=false; deferredOpen.clear(); deferredFormat.reset(); throw; }
            if (!saving) { closing=creating=false; deferredOpen.clear(); deferredFormat.reset(); }
            return;
        }
        if (answer!=IDNO) return;
    }
    if (path.empty() && !blank) DestroyWindow(hwnd);
    else load(path,fmt);
}

void Window::checkExternal() {
    if (!editor || saving || checking || !editor->doc.changed()) return;
    checking=true;
    int result=MessageBoxW(hwnd,dirty()?
        L"磁盘上的文件已变化或已移走。重新加载会丢弃未保存的修改。\n要继续并选择保存方式吗？":
        L"磁盘上的文件已变化或已移走。是否重新加载？",
        L"GigaPad",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2);
    checking=false;
    if (result==IDYES) request(editor->doc.path());
}

void Window::save(bool as,std::optional<Format> convert,bool all,Eol eol) {
    if (!as && blocked()) return;
    if (!editor || saving || (!as && eol==Eol::keep && !convert && !all && !dirty() && !editor->doc.path().empty())) return;
    if (dragging) ReleaseCapture();
    Output next;
    if (!as && editor->doc.changed()) {
        if (MessageBoxW(hwnd,L"源文件已在外部更改或移走。为保护磁盘内容，请另存到其他路径。",
                        L"GigaPad",MB_OKCANCEL|MB_ICONWARNING)!=IDOK) return;
        as=true;
    }
    if (as || editor->doc.path().empty()) {
        next.path=destination(false);
        if (next.path.empty()) return;
    }
    next.protectSource=locked;
    next.eol=eol;
    next.convert=convert;
    if (all) {
        next.replacement=replaceText;
        writeHits=std::move(search);
        next.hits=writeHits.get();
    }
    output=std::move(next);
    showBar(Bar::hidden);
    startWrite();
}
void Window::startWrite() {
    saveError=nullptr;
    if (output.exportLines) {
        if (dragging) ReleaseCapture();
        high=0;
        SetFocus(hwnd);
        EnableWindow(field,FALSE);
        if (replacement) EnableWindow(replacement,FALSE);
    }
    writeState.cancel=false;
    writeState.percent=0;
    writeState.losses=0;
    saveReady=false;
    committed=false;
    saving=true;
    updateCaret(false);
    try {
        writer=std::jthread([this] {
            try { committed=editor->doc.write(output,writeState); }
            catch (...) { saveError=std::current_exception(); }
            saveReady.store(true);
            PostMessageW(hwnd,savedMessage,0,0);
        });
    } catch (...) {
        saving=closing=creating=false;
        deferredOpen.clear();
        if (output.exportLines) {
            search=std::move(writeHits);
            EnableWindow(field,TRUE);
            if (replacement) EnableWindow(replacement,TRUE);
        } else writeHits.reset();
        throw;
    }
    invalidate();
}
void Window::finishSave() {
    if (!saving || !writer.joinable() || !saveReady.load()) return;
    writer.join();
    saveReady=false;
    if (output.exportLines) {
        search=std::move(writeHits);
        EnableWindow(field,TRUE);
        if (replacement) EnableWindow(replacement,TRUE);
        SetFocus(field);
    } else writeHits.reset();
    bool reset=output.hits || output.convert || output.eol!=Eol::keep;
    output.hits=nullptr;
    visible.clear();
    grid.clear();
    pendingEnd=false;
    lastProgress=0;
    if (saveError) {
        try { std::rethrow_exception(saveError); }
        catch (const LossWarning&) {
            auto msg=L"目标编码无法表示 "+std::to_wstring(writeState.losses)+
                L" 个字符。继续将用问号替换这些字符并保存。\n是否继续？";
            if (MessageBoxW(hwnd,msg.c_str(),L"GigaPad",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)==IDYES) {
                output.acceptLoss=true;
                return startWrite();
            }
            saveError=nullptr;
        } catch (const SpaceError& e) {
            auto msg=L"磁盘空间不足。需要 "+std::to_wstring(e.need)+L" 字节（含安全余量），可用 "+
                std::to_wstring(e.available)+L" 字节。\n请使用“另存为”保存到其他盘符。";
            MessageBoxW(hwnd,msg.c_str(),L"GigaPad",MB_OK|MB_ICONWARNING);
            saveError=nullptr;
        } catch (...) {}
    }
    saving=false;
    auto next=std::move(deferredOpen);
    deferredOpen.clear();
    auto fmt=deferredFormat;
    deferredFormat.reset();
    bool close=closing,blank=creating;
    closing=creating=false;
    invalidate(true);
    if (saveError) std::rethrow_exception(saveError);
    if (output.exportLines) {
        if (committed) notify(L"已导出 "+std::to_wstring(writeState.lines)+L" 行    "+
            std::to_wstring(writeState.bytes)+L" 字节    "+
            std::to_wstring(GetTickCount64()-exportStart)+L" ms",10000);
        else if (writeState.cancel) notify(L"导出已取消，未写入目标文件。");
        else notify(L"导出未完成，目标文件未更改。");
        return;
    }
    if (!committed) return;
    editor->saved();
    locked=attributeLock=editor->doc.readOnly();
    if (reset) editor->detectNewline();
    if (output.eol!=Eol::keep) editor->newline=output.eol==Eol::lf?L"\n":L"\r\n";
    SetPropW(hwnd,L"GigaPad.SaveGeneration",
             HANDLE(UINT_PTR(GetPropW(hwnd,L"GigaPad.SaveGeneration"))+1));
    cellLine.reset();
    if (reset) { sampled=false; top=horizontal=0; editor->place(editor->first()); }
    auto& path=editor->doc.path();
    name=path.substr(path.find_last_of(L"\\/")+1);
    if (!_wcsicmp(path.c_str(),settings.file.c_str())) settings.file.clear();
    else settings.remember(path);
    title();
    if (close) DestroyWindow(hwnd);
    else if (blank || !next.empty()) load(next,fmt);
}

void Window::copy(bool cut) {
    if (cut && blocked()) return;
    auto& e=*editor;
    if (e.box) {
        clipboard(e.columnCopy());
        if (cut) input({});
        return;
    }
    if (e.sel.empty()) return;
    Offset n=e.sel.last()-e.sel.first();
    if (n>clipboardLimit) {
        MessageBoxW(hwnd,L"请分段复制，每次最多 8 MiB。原文未更改。",L"GigaPad",MB_ICONINFORMATION);
        return;
    }
    auto text=decode(e.doc.table().read(e.sel.first(),n),e.doc.format().encoding);
    if (text.find(L'\0')!=text.npos) throw std::invalid_argument("Clipboard selection contains NUL");
    clipboard(text);
    if (cut) input({});
}

void Window::clipboard(std::wstring_view text) {
    if (text.size()>clipboardLimit || text.find(L'\0')!=text.npos) throw std::length_error("Clipboard text");
    Clipboard cb(hwnd);
    auto bytes=(text.size()+1)*sizeof(wchar_t);
    HGLOBAL h=GlobalAlloc(GMEM_MOVEABLE,bytes);
    if (!h) winError("GlobalAlloc");
    auto p=GlobalLock(h);
    if (!p) { GlobalFree(h); winError("GlobalLock"); }
    std::memcpy(p,text.data(),bytes-sizeof(wchar_t));
    static_cast<wchar_t*>(p)[text.size()]=0;
    GlobalUnlock(h);
    if (!EmptyClipboard() || !SetClipboardData(CF_UNICODETEXT,h)) {
        GlobalFree(h);
        winError("SetClipboardData");
    }
}

void Window::paste() {
    if (blocked()) return;
    Clipboard cb(hwnd);
    auto h=GetClipboardData(CF_UNICODETEXT);
    if (!h) return;
    auto count=GlobalSize(h)/sizeof(wchar_t);
    auto p=static_cast<const wchar_t*>(GlobalLock(h));
    if (!p) winError("GlobalLock");
    try {
        auto n=wcsnlen(p,count);
        if (n==count || n>clipboardLimit) throw std::length_error("Clipboard text invalid or too large");
        auto s=editor->normalizePaste({p,n});
        if (!s.empty()) input(s);
    } catch (...) { GlobalUnlock(h); throw; }
    GlobalUnlock(h);
}

void Window::input(std::wstring_view text) {
    if (!editor || saving || csv || blocked()) return;
    resetSearch();
    bool wasDirty=dirty();
    if (editor->box) editor->columnEdit(text);
    else editor->insert(text);
    if (wasDirty!=dirty()) title();
    visible.clear();
    invalidate(true);
}

void Window::invoke(Action a) {
    if (saving) return;
    switch (a) {
    case exportMatches: exportLines(); break;
    case toggleLock: toggleReadOnly(); break;
    case inputCRLF: case inputLF:
        editor->newline=a==inputLF?L"\n":L"\r\n";
        notify(a==inputLF?L"后续输入使用 LF，已有内容未更改。":L"后续输入使用 CRLF，已有内容未更改。");
        break;
    case saveCRLF: case saveLF: case saveAsCRLF: case saveAsLF:
        save(a>=saveAsCRLF,{},false,a==saveLF || a==saveAsLF?Eol::lf:Eol::crlf);
        break;
    case openFile: askOpen(); break;
    case newFile: request({},true); break;
    case saveAs: save(true); break;
    case reloadFile: if (!editor->doc.path().empty()) request(editor->doc.path()); break;
    case findReplace: showBar(Bar::replace); break;
    case replaceOne: case replaceAll: replaceMatch(a==replaceAll); break;
    case menu: case encodingMenu: case separatorMenu: case eolMenu: {
        POINT pt{}; GetCursorPos(&pt); popup(a,pt); break;
    }
    case themeAuto: case themeLight: case themeDark:
        settings.theme=int(a)-themeAuto; theme(); break;
    case sepComma: case sepTab: case sepSemi: case sepPipe:
        separator=L",\t;|"[int(a)-sepComma]; cellLine.reset(); grid.clear(); invalidate(); break;
    case copyText: copy(false); break;
    case cutText: copy(true); break;
    case pasteText: paste(); break;
    case selectText:
        editor->place(editor->doc.size()); editor->place(editor->first(),true); invalidate(true); break;
    case cellCopy: if (cellLine) clipboard(cell); break;
    case editRow: if (cellLine) { auto n=*cellLine; switchCsv(); jump(n+1); } break;
    case copyRow: {
        auto line=csv?cellLine.value():editor->current();
        auto r=editor->row(line);
        if (r.end-r.start>clipboardLimit || (!editor->doc.lineOf(r.end) && r.end==editor->doc.size()))
            throw std::length_error("Line too long or not yet indexed");
        clipboard(decode(editor->doc.table().read(r.start,r.end-r.start),r.encoding));
        break;
    }
    case saveFile: save(); break;
    case undoEdit: case redoEdit:
        if (blocked()) return;
        if (editor && !csv) {
            resetSearch();
            editor->undo(a==redoEdit);
            title();
            visible.clear();
            invalidate(true);
        }
        break;
    case smaller: setZoom(zoom-10); break;
    case larger: setZoom(zoom+10); break;
    case normal: setZoom(100); break;
    case toggleCsv: switchCsv(); break;
    case findText: showBar(Bar::find); break;
    case goLine: showBar(Bar::line); break;
    case matchCase: case useRegex:
        if (bar==Bar::find || bar==Bar::replace) {
            if (a==matchCase) query.matchCase=!query.matchCase;
            else query.regex=!query.regex;
            fieldChanged();
            SetFocus(field);
        }
        break;
    case previousHit: case nextHit:
        if (bar!=Bar::hidden) { SetFocus(field); submit(a==previousHit?-1:1); }
        break;
    case closeBar: showBar(Bar::hidden); break;
    default:
        if (a>=recentFirst && size_t(a-recentFirst)<settings.recent.size())
            request(settings.recent[a-recentFirst]);
        else if (a>=interpretFirst && a<=exportFirst+4 && int(a)%10<5) {
            const Format list[]={{Encoding::utf8},{Encoding::utf8,3},{Encoding::gbk},
                                 {Encoding::gb18030},{Encoding::utf16le,2}};
            auto fmt=list[int(a)%10];
            if (a<convertFirst) {
                if (!editor->doc.path().empty()) request(editor->doc.path(),false,fmt);
            } else save(a>=exportFirst,fmt);
        }
        break;
    }
}

void Window::key(UINT code) {
    bool ctrl=GetKeyState(VK_CONTROL)<0, shift=GetKeyState(VK_SHIFT)<0;
    if (saving) { if (code==VK_ESCAPE) writeState.cancel=true; return; }
    pendingEnd=false;
    if (code==VK_ESCAPE) return showBar(Bar::hidden);
    if (ctrl && code=='C' && shift) return switchCsv();
    if (ctrl && shift && code=='R') return toggleReadOnly();
    if (ctrl && code=='H') return showBar(Bar::replace);
    if (ctrl && code=='N') return request({},true);
    if (ctrl && code=='F') return showBar(Bar::find);
    if (ctrl && code=='G') return showBar(Bar::line);
    if (code==VK_F3) {
        if (bar!=Bar::find && bar!=Bar::replace) showBar(Bar::find);
        return submit(shift?-1:1);
    }
    if (ctrl) {
        if (code=='O') return askOpen();
        if (code=='S') return save(shift);
        if (code=='Z') return invoke(shift?redoEdit:undoEdit);
        if (code=='Y') return invoke(redoEdit);
        if (code==VK_OEM_PLUS || code==VK_ADD) return invoke(larger);
        if (code==VK_OEM_MINUS || code==VK_SUBTRACT) return invoke(smaller);
        if (code=='0') return invoke(normal);
    }
    if (!editor) return;
    if (csv) return csvKey(code,ctrl);
    auto& e=*editor;
    if (ctrl) {
        if (code=='C' || code=='X') return copy(code=='X');
        if (code=='V') return paste();
        if (code=='A') {
            e.place(e.doc.size());
            e.place(e.first(),true);
            return invalidate(true);
        }
    }
    if (code==VK_DELETE || code==VK_BACK) {
        if (blocked()) return;
        resetSearch();
        if (e.box) e.columnEdit({},code==VK_BACK?-1:1);
        else e.erase(code==VK_BACK);
        visible.clear();
        title();
    } else if (code>=VK_PRIOR && code<=VK_DOWN) {
        e.box.reset();
        e.navigate(code,page(),shift,ctrl);
        pendingEnd=ctrl && code==VK_END && !e.doc.lineOf(e.sel.caret);
    } else return;
    invalidate(true);
}

void Window::positionIme() {
    HIMC ic=ImmGetContext(hwnd);
    if (!ic) return;
    COMPOSITIONFORM comp{CFS_POINT,caretPoint,{}};
    ImmSetCompositionWindow(ic,&comp);
    LONG bottom=caretPoint.y+LONG(lineHeight()*scale);
    CANDIDATEFORM candidate{0,CFS_EXCLUDE,{caretPoint.x,bottom},
                             {caretPoint.x,caretPoint.y,caretPoint.x+2,bottom}};
    ImmSetCandidateWindow(ic,&candidate);
    LOGFONTW lf{};
    lf.lfHeight=-LONG(em()*scale);
    wcscpy(lf.lfFaceName,L"Microsoft YaHei UI");
    ImmSetCompositionFontW(ic,&lf);
    ImmReleaseContext(hwnd,ic);
}

void Window::updateCaret(bool show,float x,float y) {
    show=show && focused && !saving;
    if (!show) {
        if (caretVisible) DestroyCaret();
        caretVisible=false;
        return;
    }
    POINT p{LONG(std::lround(x*scale)),LONG(std::lround(y*scale))};
    if (caretVisible && p.x==caretPoint.x && p.y==caretPoint.y) return;
    bool create=!caretVisible;
    if (create) CreateCaret(hwnd,nullptr,std::max(1,int(std::round(1.5f*scale))),
                            int((lineHeight()-4)*scale));
    caretPoint=p;
    SetCaretPos(p.x,p.y);
    if (create) ShowCaret(hwnd);
    caretVisible=true;
    positionIme();
}
}
