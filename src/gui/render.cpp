#include "window.hpp"
#include <cwchar>

namespace gp::ui {
namespace {
void checked(HRESULT hr) {
    if (FAILED(hr)) throw std::system_error(hr,std::system_category(),"Direct2D / DirectWrite");
}
constexpr unsigned ink=0x192e47, muted=0x5b7085, blue=0x135fc4, paper=0xffffff;
bool cjk(wchar_t c) {
    return (c>=0x2e80 && c<=0x9fff) || (c>=0xf900 && c<=0xfaff) || (c>=0xff00 && c<=0xffef);
}
float xAt(IDWriteTextLayout* layout, size_t pos) {
    FLOAT x{},y{};
    DWRITE_HIT_TEST_METRICS m{};
    checked(layout->HitTestTextPosition(UINT32(pos),FALSE,&x,&y,&m));
    return x;
}
const wchar_t* encodingName(Format f) {
    switch (f.encoding) {
    case Encoding::utf8: return f.bom ? L"UTF-8 BOM" : L"UTF-8";
    case Encoding::utf16le: return L"UTF-16 LE";
    case Encoding::gbk: return L"GBK";
    default: return L"GB18030";
    }
}
std::wstring sizeText(Offset size) {
    if (size < 1024) return std::to_wstring(size)+L" B";
    double amount = double(size);
    unsigned i = 0;
    const wchar_t* units[] = {L"B",L"KiB",L"MiB",L"GiB",L"TiB"};
    while (amount>=1024 && i<4) { amount/=1024; ++i; }
    wchar_t s[48];
    swprintf(s,48,L"%.2f %ls",amount,units[i]);
    return s;
}
}

void Window::resources() {
    checked(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
    checked(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
                                 reinterpret_cast<IUnknown**>(write.GetAddressOf())));
    auto format = [&](ComPtr<IDWriteTextFormat>& to, float size,DWRITE_FONT_WEIGHT weight) {
        checked(write->CreateTextFormat(L"Microsoft YaHei UI",nullptr,weight,DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,size,L"zh-CN",&to));
        to->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        to->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    };
    format(ui,13,DWRITE_FONT_WEIGHT_NORMAL);
    format(heading,21,DWRITE_FONT_WEIGHT_SEMI_BOLD);
    setFont();
    prepareTarget();
}

void Window::setFont() {
    checked(write->CreateTextFormat(L"Consolas",nullptr,DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,em(),L"zh-CN",
            font.ReleaseAndGetAddressOf()));
    font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    font->SetIncrementalTabStop(em()*2.2f);
}

void Window::discard() {
    brush.Reset();
    target.Reset();
}

void Window::resize() {
    RECT rc{};
    GetClientRect(hwnd,&rc);
    scale = dpiFor(hwnd)/96.f;
    width = rc.right/scale;
    height = rc.bottom/scale;
    sizeBar();
    if (target && rc.right && rc.bottom) {
        target->SetDpi(96*scale,96*scale);
        if (FAILED(target->Resize(D2D1::SizeU(rc.right,rc.bottom)))) discard();
    }
    invalidate();
}

void Window::rect(float x,float y,float w,float h,unsigned rgb,float radius) {
    if (w<=0 || h<=0) return;
    brush->SetColor(D2D1::ColorF(color(rgb)));
    auto r = D2D1::RectF(x,y,x+w,y+h);
    if (radius) target->FillRoundedRectangle(D2D1::RoundedRect(r,radius,radius),brush.Get());
    else target->FillRectangle(r,brush.Get());
}

void Window::label(std::wstring_view s,float x,float y,float w,float h,unsigned rgb,
                   IDWriteTextFormat* f,DWRITE_TEXT_ALIGNMENT align) {
    if (w<=0 || s.empty()) return;
    if (!f) f=ui.Get();
    f->SetTextAlignment(align);
    brush->SetColor(D2D1::ColorF(color(rgb)));
    target->DrawText(s.data(),UINT32(s.size()),f,D2D1::RectF(x,y,x+w,y+h),
                     brush.Get(),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
}

std::vector<Button> Window::buttons() const {
    return {{openFile,48,72,L"打开"},{saveFile,122,64,L"保存"},
            {undoEdit,201,64,L"撤销"},{redoEdit,266,64,L"重做"},
            {toggleCsv,343,86,csv?L"CSV 只读":L"CSV 视图"},{findText,432,62,L"查找"},
            {goLine,496,56,L"跳行"},
            {csv?separatorMenu:findReplace,553,std::min(86.f,width-701),csv?
               (separator==L'\t'?L"Tab ▾":separator==L';'?L";  ▾":separator==L'|'?L"|  ▾":L",  ▾"):L"替换"},
            {smaller,width-144,32,L"−"},{normal,width-112,64,nullptr},{larger,width-48,32,L"＋"}};
}

Action Window::buttonAt(float x,float y) const {
    if (y<46 && x<46) return menu;
    if (editor && y>=height-status) {
        if (x<84) return toggleCsv;
        if (x<150) return toggleLock;
        x-=statusShift();
        if (x>=width-375 && x<width-275) return eolMenu;
        if (x>=width-275 && x<width-184) return encodingMenu;
    }
    if (y>=46 && y<toolbar) return barButton(x,y);
    if (y>=7 && y<39)
        for (auto b:buttons()) if (x>=b.x && x<b.x+b.width) return b.action;
    if (!editor && std::abs(x-width/2)<82 && std::abs(y-height/2-52)<20) return openFile;
    return none;
}

void Window::layout() {
    auto& e = *editor;
    lines = e.doc.indexedLines();
    auto active = e.doc.lineOf(e.sel.caret);
    if (reveal && active) {
        if (*active < top) top=*active;
        else if (*active >= top+page()) top=*active-page()+1;
    }
    top = std::min(top,lastTop());
    gutter = std::max(52.f,24.f+std::to_wstring(lines).size()*em()*.56f);
    visible.clear();
    float widest = 0;
    for (Offset n=top;n<lines && n<=top+page();++n) {
        Row row = e.row(n,active==n ? std::optional(e.sel.caret) : std::nullopt);
        ComPtr<IDWriteTextLayout> l;
        checked(write->CreateTextLayout(row.text.c_str(),UINT32(row.text.size()),font.Get(),
                                       2000000,lineHeight(),&l));
        for (UINT32 i=0;i<row.text.size();) {
            if (!cjk(row.text[i])) { ++i; continue; }
            UINT32 a=i++;
            while (i<row.text.size() && cjk(row.text[i])) ++i;
            l->SetFontFamilyName(L"Microsoft YaHei UI",{a,i-a});
        }
        DWRITE_TEXT_METRICS m{};
        checked(l->GetMetrics(&m));
        widest = std::max(widest,m.widthIncludingTrailingWhitespace);
        if (reveal && n==active) {
            auto x=xAt(l.Get(),row.index(e.sel.caret,e.doc));
            if (x<horizontal) horizontal=std::max(0.f,x-24);
            if (x>horizontal+contentWidth()-4) horizontal=x-contentWidth()+12;
        }
        visible.push_back({std::move(row),std::move(l)});
    }
    extent=std::ceil(widest)+16;
    horizontal=std::clamp(horizontal,0.f,std::max(0.f,extent-contentWidth()));
    if (active) reveal=false;
}

void Window::drawRows() {
    auto& e=*editor;
    auto active=e.doc.lineOf(e.sel.caret);
    float lh=lineHeight(), x=gutter+12-horizontal;
    float bottom=height-status;
    rect(0,toolbar,gutter,bottom-toolbar,0xf4f7fb);
    rect(gutter-1,toolbar,1,bottom-toolbar,0xe2e9f0);
    bool show=false;
    float cx=0,cy=0;
    target->PushAxisAlignedClip(D2D1::RectF(0,toolbar,width,bottom),D2D1_ANTIALIAS_MODE_ALIASED);
    for (size_t i=0;i<visible.size();++i) {
        auto& [r,l]=visible[i];
        auto n=top+i;
        float y=toolbar+i*lh;
        if (active==n) {
            rect(0,y,width,lh,0xf0f6ff);
            rect(0,y,3,lh,blue);
        }
        label(std::to_wstring(n+1),2,y,gutter-13,lh,active==n ? blue : muted,font.Get(),
              DWRITE_TEXT_ALIGNMENT_TRAILING);
        if (r.base!=r.start) label(L"…",gutter-11,y,11,lh,blue);
        target->PushAxisAlignedClip(D2D1::RectF(gutter,y,width,y+lh),D2D1_ANTIALIAS_MODE_ALIASED);
        if (e.box && n>=e.box->first() && n<=e.box->last()) {
            auto [a,b]=e.box->range(r.text);
            float left=xAt(l.Get(),a),right=xAt(l.Get(),b);
            rect(x+left,y,std::max(1.5f,right-left),lh,a==b?blue:0xbddaff);
        } else if (!e.box && !e.sel.empty() && e.sel.last()>r.base && e.sel.first()<r.after) {
            auto a=r.index(e.sel.first(),e.doc), b=r.index(e.sel.last(),e.doc);
            float left=xAt(l.Get(),a), right=xAt(l.Get(),b);
            if (e.sel.last()>r.end) right+=em()*.6f;
            rect(x+left,y,std::max(1.f,right-left),lh,hitIndex?0xffda76:0xbddaff);
        }
        brush->SetColor(D2D1::ColorF(color(ink)));
        target->DrawTextLayout(D2D1::Point2F(x,y),l.Get(),brush.Get());
        if (n==active && e.sel.caret>=r.base && e.sel.caret<=r.limit) {
            cx=x+xAt(l.Get(),r.index(e.sel.caret,e.doc));
            cy=y+2;
            show=cx>=gutter && cx<width && y+lh<=bottom+1;
        }
        target->PopAxisAlignedClip();
    }
    target->PopAxisAlignedClip();
    updateCaret(show,cx,cy);
}

void Window::drawStatus() {
    float y=height-status;
    rect(0,y,width,status,0x1b354f);
    if (!editor || saving) {
        std::wstring msg=L"就绪";
        if (saving) msg=std::wstring(output.exportLines?L"导出命中行  ":L"安全写入  ")+
            std::to_wstring(writeState.percent.load())+L"%    Esc 取消";
        label(msg,16,y,width-32,status,paper);
        return;
    }
    auto& d=editor->doc;
    auto pos=editor->sel.caret;
    auto n=d.lineOf(pos);
    std::wstring where=L"定位中…";
    if (csv && cellLine) where=L"Row "+std::to_wstring(*cellLine+1)+L", Col "+
        std::to_wstring(cellColumn+1)+L" ["+header+L"]";
    else if (editor->box) where=L"矩形选区  "+std::to_wstring(editor->box->last()-editor->box->first()+1)+L" 行";
    else if (csv) where=L"首行冻结   "+std::to_wstring(columns.size())+L" 列";
    else if (n) {
        auto r=editor->row(*n,pos);
        auto k=r.index(pos,d);
        auto col=k-std::count_if(r.text.begin(),r.text.begin()+k,[](wchar_t c){
            return c>=0xdc00 && c<=0xdfff;
        });
        where=L"行 "+std::to_wstring(*n+1)+(r.base==r.start
              ? L"   列 "+std::to_wstring(col+1)
              : L"   字节列 "+std::to_wstring(pos-r.start+1));
    }
    double pct=d.originalSize() ? 100.*d.indexed()/d.originalSize() : 100;
    wchar_t info[120];
    auto shift=statusShift();
    if (shift) swprintf(info,120,L"索引 %.0f%%",std::floor(pct));
    else swprintf(info,120,L"打开 %.2f ms    索引 %.0f%%",openMs,std::floor(pct));
    rect(0,y,84,status,csv?0x106c68:0x165eab);
    label(csv?L"表格浏览":L"纯文本",0,y,84,status,paper,nullptr,DWRITE_TEXT_ALIGNMENT_CENTER);
    rect(84,y,66,status,locked?0xa7481c:0x2b4965);
    label(locked?L"已锁定":L"未锁定",84,y,66,status,paper,nullptr,DWRITE_TEXT_ALIGNMENT_CENTER);
    if (!notice.empty()) {
        label(notice,163,y,width-170,status,0xc7efff);
        return;
    }
    float right=width+shift;
    float split=std::max(159.f,right-(csv?665:574));
    label(name,161,y,split-168,status,paper);
    label(where,split,y,right-split-465,status,0xc7efff);
    label(sizeText(d.size()),right-461,y,80,status,paper,nullptr,DWRITE_TEXT_ALIGNMENT_TRAILING);
    label(editor->newlineLabel(),right-375,y,100,status,0xc7efff,nullptr,DWRITE_TEXT_ALIGNMENT_CENTER);
    label(encodingName(d.format()),right-275,y,91,status,paper,nullptr,DWRITE_TEXT_ALIGNMENT_CENTER);
    label(info,right-184,y,174-shift,status,paper,nullptr,DWRITE_TEXT_ALIGNMENT_TRAILING);
    if (pct<100) rect(0,y,width*float(pct)/100,2,0x4bcced);
}

void Window::prepareTarget() {
    if (!target && width>0 && height>0) {
        auto props=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                     D2D1::PixelFormat(),96*scale,96*scale);
        checked(factory->CreateHwndRenderTarget(props,D2D1::HwndRenderTargetProperties(hwnd,
                D2D1::SizeU(UINT32(std::lround(width*scale)),UINT32(std::lround(height*scale))),
                D2D1_PRESENT_OPTIONS_IMMEDIATELY),&target));
        checked(target->CreateSolidColorBrush(D2D1::ColorF(color(ink)),&brush));
        target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    }
}

void Window::paint() {
    if (width<=0 || height<=0 || IsIconic(hwnd)) return;
    prepareTarget();
    if (editor && !saving) {
        if (csv) layoutCsv();
        else layout();
    }
    scrollbars();
    target->BeginDraw();
    target->Clear(D2D1::ColorF(dark?0x101923:paper));
    rect(0,0,width,toolbar,0xf7f9fc);
    rect(0,toolbar-1,width,1,0xdce4ee);
    rect(11,9,28,28,hover==menu?0x165eab:0x155ebe,6);
    for (int i=0;i<3;++i) rect(19,17+i*5,i==2?8:13,2,paper);
    rect(193,13,1,20,0xd6e0ea);
    rect(336,13,1,20,0xd6e0ea);
    for (auto b:buttons()) {
        bool disabled=saving || (locked && (b.action==saveFile || b.action==undoEdit ||
            b.action==redoEdit || b.action==findReplace)) || (b.action==saveFile && !dirty()) ||
            (b.action>=toggleCsv && !editor) || (b.action==undoEdit && (csv || !dirty())) ||
            (b.action==redoEdit && (csv || !editor || !editor->canRedo()));
        bool hot=!disabled && (hover==b.action || (b.action==toggleCsv && csv) ||
                  (b.action==findText && bar==Bar::find) || (b.action==findReplace && replacement) || (b.action==goLine && bar==Bar::line));
        if (hot) rect(b.x,7,b.width,32,0xe0edff,5);
        label(b.label ? b.label : std::to_wstring(zoom)+L"%",b.x,7,b.width,32,
              disabled ? 0x9daebf : hot ? blue : ink,nullptr,DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    drawBar();
    if (editor && !saving && csv) drawCsv();
    else if (editor && !saving) drawRows();
    else {
        updateCaret(false);
        if (!saving) {
            float y=height/2;
            label(L"GigaPad",0,y-64,width,38,ink,heading.Get(),DWRITE_TEXT_ALIGNMENT_CENTER);
            label(L"将文本或 CSV 文件拖到此处",0,y-18,width,28,muted,nullptr,DWRITE_TEXT_ALIGNMENT_CENTER);
            rect(width/2-82,y+32,164,40,hover==openFile ? 0x0e4f9e : blue,6);
            label(L"打开文件    Ctrl+O",0,y+32,width,40,paper,nullptr,DWRITE_TEXT_ALIGNMENT_CENTER);
        } else label(std::wstring(output.exportLines?L"正在导出命中行   ":L"正在安全写入   ")+std::to_wstring(writeState.percent.load())+L"%     Esc 取消",0,height/2-18,width,36,muted,nullptr,
                     DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    drawStatus();
    auto hr=target->EndDraw();
    if (hr==D2DERR_RECREATE_TARGET) { discard(); invalidate(); return; }
    checked(hr);
    if (replacement) RedrawWindow(replacement,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
    if (field) RedrawWindow(field,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
    if (firstFrame && !saving) {
        openMs=std::chrono::duration<double,std::milli>(Clock::now()-started).count();
        SetPropW(hwnd,L"GigaPad.OpenUs",reinterpret_cast<HANDLE>(UINT_PTR(openMs*1000)));
        firstFrame=false;
        invalidate();
    }
}

void Window::hit(float x,float y,bool extend) {
    if (visible.empty()) return;
    int i=std::clamp(int((y-toolbar)/lineHeight()),0,int(visible.size())-1);
    auto& [row,l]=visible[i];
    BOOL trail{},inside{};
    DWRITE_HIT_TEST_METRICS m{};
    checked(l->HitTestPoint(x-gutter-12+horizontal,lineHeight()/2,&trail,&inside,&m));
    auto at=x<=gutter ? row.start : row.byteAt(m.textPosition+(trail?m.length:0));
    if (columnDrag) {
        if (row.base!=row.start) throw std::length_error("Column outside 16 KiB slice");
        auto col=displayWidth(std::wstring_view(row.text).substr(0,row.index(at,editor->doc)));
        auto n=top+i;
        Box box=editor->box.value_or(Box{n,n,col,col});
        box.line=n;
        box.column=col;
        if (box.last()-box.first()>=MAX_COLUMN_EDIT_LINES) {
            ReleaseCapture();
            throw std::length_error("Column selection exceeds 20,000 lines");
        }
        editor->place(at);
        editor->box=box;
    } else editor->place(at,extend);
    invalidate(true);
}
}
