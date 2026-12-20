#include "window.hpp"

namespace gp::ui {
namespace {
constexpr float barY=46;
float edge(float w) { return std::clamp(w*.34f,190.f,480.f); }
}

void Window::sizeBar() {
    if (!field) return;
    auto px=[&](float x){return int(std::lround(x*scale));};
    MoveWindow(field,px(22),px(barY+11),px(edge(width)-32),px(23),TRUE);
    if (replacement) MoveWindow(replacement,px(22),px(barY+55),px(edge(width)-106),px(23),TRUE);
    auto font=CreateFontW(-px(15),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                 OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
    SendMessageW(field,WM_SETFONT,WPARAM(font),TRUE);
    if (replacement) SendMessageW(replacement,WM_SETFONT,WPARAM(font),TRUE);
    if (fieldFont) DeleteObject(fieldFont);
    fieldFont=font;
}

void Window::resetSearch() {
    // jthread requests stop and joins before any piece mutation or remap.
    search.reset();
    if (field) {
        RemovePropW(field,L"GigaPad.MatchStartPlusOne");
        RemovePropW(field,L"GigaPad.MatchEnd");
    }
    direction=0;
    resume.reset();
    hitIndex.reset();
    pendingLine.reset();
    debounce=0;
    updated=false;
    feedback.clear();
}

void Window::showBar(Bar mode) {
    if (mode!=Bar::hidden && (!editor || saving)) return;
    if (mode==Bar::replace && blocked()) return;
    if (mode==Bar::find || mode==Bar::replace) {
        auto ext=name.rfind(L'.');
        headerDefault=csv || (ext!=name.npos &&
            (!_wcsicmp(name.c_str()+ext,L".csv") || !_wcsicmp(name.c_str()+ext,L".tsv"))) ||
            (headerDefault && (bar==Bar::find || bar==Bar::replace));
    }
    if (mode==bar && field) {
        SetFocus(field);
        SendMessageW(field,EM_SETSEL,0,-1);
        return;
    }
    if (dragging) ReleaseCapture();
    high=0;
    resetSearch();
    bar=mode;
    toolbar=barY+(bar==Bar::hidden?0:bar==Bar::replace?88:44);
    if (replacement) {
        DestroyWindow(replacement);
        replacement=nullptr;
    }
    if (field) {
        DestroyWindow(field);
        field=nullptr;
        if (fieldFont) DeleteObject(fieldFont);
        fieldFont=nullptr;
    }
    if (bar==Bar::hidden) {
        if (IsWindowVisible(hwnd)) SetFocus(hwnd);
    } else {
        // Search highlights are byte selections in the original text.
        if (bar!=Bar::line && csv) {
            csv=false;
            grid.clear();
            horizontal=0;
            if (top) ++top;
        }
        field=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,
                0,0,0,0,hwnd,HMENU(101),GetModuleHandleW(nullptr),nullptr);
        if (!field) winError("create search field");
        if (bar==Bar::replace) {
            replacement=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,
                0,0,0,0,hwnd,HMENU(102),GetModuleHandleW(nullptr),nullptr);
            if (!replacement) winError("create replacement field");
            SendMessageW(replacement,EM_SETLIMITTEXT,4096,0);
            SetWindowTextW(replacement,replaceText.c_str());
        }
        sizeBar();
        SendMessageW(field,EM_SETLIMITTEXT,bar==Bar::line?21:4096,0);
        if (bar!=Bar::line) SetWindowTextW(field,query.text.c_str());
        feedback=bar!=Bar::line?L"输入关键词，Enter 查找":L"输入行号，从 1 开始";
        SetFocus(field);
        SendMessageW(field,EM_SETSEL,0,-1);
    }
    invalidate();
}

void Window::fieldChanged() {
    resetSearch();
    if (bar!=Bar::line && field) {
        std::wstring text(GetWindowTextLengthW(field)+1,0);
        text.resize(GetWindowTextW(field,text.data(),int(text.size())));
        query.text=std::move(text);
        if (!query.text.empty()) debounce=GetTickCount64()+300;
    }
    invalidate();
}

void Window::jump(Offset n) {
    auto& d=editor->doc;
    if (!n) { feedback=L"请输入正整数行号"; return; }
    auto where=d.lineStart(n-1);
    if (!where) {
        if (d.indexed()<d.originalSize()) {
            pendingLine=n;
            feedback=L"正在索引，完成后跳到第 "+std::to_wstring(n)+L" 行";
        } else {
            pendingLine.reset();
            feedback=L"行号越界，共 "+std::to_wstring(d.indexedLines())+L" 行";
        }
        invalidate();
        return;
    }
    pendingLine.reset();
    editor->place(n==1?editor->first():*where);
    horizontal=0;
    top=csv ? (n>1?n-2:0) : n-1;
    showBar(Bar::hidden);
    invalidate(!csv);
}

void Window::submit(int step) {
    if (!field || !editor || saving) return;
    if (bar==Bar::line) {
        wchar_t text[24]{};
        GetWindowTextW(field,text,24);
        Offset n=0;
        for (auto p=text;*p;++p) {
            if (*p<L'0' || *p>L'9' || n>(UINT64_MAX-(*p-L'0'))/10) {
                feedback=L"请输入有效的 64 位行号";
                invalidate();
                return;
            }
            n=n*10+(*p-L'0');
        }
        jump(n);
        invalidate();
        return;
    }
    if (query.text.empty()) return;
    debounce=0;
    if (!search) search=std::make_unique<Search>(editor->doc,query);
    direction=step;
    updated=false;
    poll();
}

void Window::poll() {
    if (pendingLine) { jump(*pendingLine); return; }
    if (debounce && GetTickCount64()>=debounce) { submit(1); return; }
    if (!search || updated) return;
    auto& d=editor->doc;
    bool done=search->done();
    Offset count=search->count();
    if (search->failed()) {
        feedback=query.regex ? L"正则无效或搜索失败" : L"无法搜索，请检查编码和磁盘空间";
        updated=true;
        invalidate();
        return;
    }
    if (count && direction) {
        Offset index=hitIndex.value_or(0);
        bool ready=true;
        if (resume) {
            Offset lo=0,hi=count;
            while (lo<hi) {
                auto mid=lo+(hi-lo)/2;
                if (search->at(mid).begin<*resume) lo=mid+1;
                else hi=mid;
            }
            if (lo==count && !done) ready=false;
            else { index=lo<count?lo:0; resume.reset(); }
        } else if (direction<0) {
            if (hitIndex && index>0) --index;
            else if (done) index=count-1;
            else ready=false;
        } else if (hitIndex) {
            if (index+1<count) ++index;
            else if (done) index=0;
            else ready=false;
        }
        if (ready) {
            auto m=search->at(index);
            if (d.lineOf(m.begin)) {
                editor->place(m.end);
                editor->place(m.begin,true);
                hitIndex=index;
                // Publish the applied range on this edit control only. A
                // scrollbar position is not an acknowledgement of selection.
                SetPropW(field,L"GigaPad.MatchStartPlusOne",HANDLE(UINT_PTR(m.begin+1)));
                SetPropW(field,L"GigaPad.MatchEnd",HANDLE(UINT_PTR(m.end)));
                direction=0;
                invalidate(true);
            }
        }
    }
    Offset pct=done ? 100 : std::min<Offset>(99,Offset(100.*search->scanned()/std::max<Offset>(1,d.size())));
    feedback=std::to_wstring(pct)+L"%    ";
    if (hitIndex) feedback+=std::to_wstring(*hitIndex+1)+L" / ";
    feedback+=std::to_wstring(count)+L" 处";
    if (count && direction && done) feedback+=L"  等待行索引";
    updated=done && (!direction || !count);
    invalidate();
}

void Window::replaceMatch(bool all) {
    if (blocked() || !replacement || query.text.empty()) return;
    if (!search || search->failed()) { submit(1); return; }
    if (!search->count() || (all && !search->done())) {
        feedback=search->done()?L"没有匹配项":L"请等待搜索完成后再替换";
        invalidate();
        return;
    }
    if (all) {
        std::wstring message=L"全部替换 "+std::to_wstring(search->count())+
            L" 处匹配并将所有修改直接写入磁盘？\n成功后将清空撤销历史。写入期间可按 Esc 取消。";
        if (MessageBoxW(hwnd,message.c_str(),L"GigaPad",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES)
            save(false,{},true);
        return;
    }
    if (!hitIndex) return submit(1);
    auto m=search->at(*hitIndex);
    editor->place(m.end);
    editor->place(m.begin,true);
    input(replaceText);
    resume=editor->sel.caret;
    SetFocus(hwnd);
    submit(1);
}

Action Window::barButton(float x,float y) const {
    if (bar==Bar::hidden || y<barY || y>=toolbar) return none;
    float dx=x-edge(width);
    if (x>=width-48) return closeBar;
    if (bar!=Bar::line && x>=width-151 && y<barY+44) return exportMatches;
    if (dx<4) return none;
    if (replacement && y>=barY+44)
        return dx<100 ? replaceOne : dx<204 ? replaceAll : none;
    if (bar==Bar::line) return dx<86 ? nextHit : none;
    if (dx<46) return matchCase;
    if (dx<96) return useRegex;
    if (dx<138) return previousHit;
    if (dx<180) return nextHit;
    return none;
}

void Window::drawBar() {
    if (bar==Bar::hidden) return;
    auto x=edge(width);
    rect(0,barY,width,toolbar-barY,0xeaf1fa);
    rect(13,barY+5,x-13,33,0x83aada,5);
    rect(14,barY+6,x-15,31,dark?0x101923:0xffffff,4);
    auto button=[&](float left,float w,const wchar_t* s,Action a,bool on=false) {
        if (on || hover==a) rect(left,barY+6,w,31,on?0x155ebe:0xd4e3f7,4);
        label(s,left,barY+6,w,31,on?0xffffff:0x173962,nullptr,DWRITE_TEXT_ALIGNMENT_CENTER);
    };
    if (replacement) {
        rect(13,barY+49,x-13,33,0x83aada,5);
        rect(14,barY+50,x-15,31,dark?0x101923:0xffffff,4);
        auto action=[&](float pos,Action a,const wchar_t* s) {
            rect(pos,barY+50,96,31,hover==a?0x165eab:0x155ebe,5);
            label(s,pos,barY+50,96,31,0xffffff,nullptr,DWRITE_TEXT_ALIGNMENT_CENTER);
        };
        action(x+4,replaceOne,L"替换当前");
        action(x+106,replaceAll,L"全部替换");
        label(L"替换为",x-77,barY+50,65,30,0x5b7085,nullptr,DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    if (bar!=Bar::line) {
        button(x+5,39,L"Aa",matchCase,query.matchCase);
        button(x+46,49,L"正则",useRegex,query.regex);
        button(x+97,40,L"↑",previousHit);
        button(x+139,40,L"↓",nextHit);
    } else button(x+5,80,L"跳转",nextHit,true);
    auto left=x+(bar!=Bar::line?189:99);
    if (bar!=Bar::line) {
        if (canExport()) button(width-151,102,L"导出命中行",exportMatches,true);
        else label(search && !search->done()?L"等待搜索…":L"导出命中行",
                   width-151,barY,102,44,0x9daebf,nullptr,DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    label(feedback,left,barY,width-left-(bar==Bar::line?48:155),44,0x274969);
    button(width-47,36,L"×",closeBar);
    rect(0,toolbar-1,width,1,0xd2deed);
}
}
