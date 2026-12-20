#include "window.hpp"

namespace gp::ui {
void Window::sampleSeparator() {
    if (sampled) return;
    auto& d=editor->doc;
    auto bytes=d.table().read(d.format().bom,std::min<Offset>(65536,d.size()-d.format().bom));
    sampled=true;
    try { separator=detectSeparator(decode(bytes,d.format().encoding,true)); }
    catch (const std::exception&) { separator=L','; }
}
void Window::switchCsv() {
    if (!editor || saving) return;
    if (dragging) ReleaseCapture();
    showBar(Bar::hidden);
    sampleSeparator();
    editor->box.reset();
    cellLine.reset();
    csv=!csv;
    visible.clear();
    grid.clear();
    horizontal=0;
    updateCaret(false);
    reveal=false;
    if (csv && top) --top;
    else if (!csv && top) ++top;
    invalidate();
}

void Window::layoutCsv() {
    auto& doc=editor->doc;
    lines=doc.indexedLines();
    if (lines>1 && doc.lineStart(lines-1)==doc.size()) --lines;
    top=std::min(top,lastTop());
    gutter=std::max(52.f,24.f+std::to_wstring(lines).size()*em()*.56f);
    grid.clear();
    columns.clear();
    // Treat the header and this viewport as independent input ranges.
    // A quoted line break can be joined while both halves are in view.
    auto header=doc.viewport(0,1);
    grid.emplace_back(0,parseCsv(header.at(0),separator));
    if (lines>top+1) {
        auto rows=doc.viewport(top+1,std::min<Offset>(page(),lines-top-1));
        for (size_t i=0;i<rows.size();++i) {
            auto physical=top+i+1;
            auto text=std::move(rows[i]);
            auto parsed=parseCsv(text,separator);
            while (!parsed.complete && i+1<rows.size() && text.size()<16384) {
                text+=editor->newline;
                text+=rows[++i];
                parsed=parseCsv(text,separator);
            }
            grid.emplace_back(physical,std::move(parsed));
        }
    }
    for (auto& [line,row]:grid) {
        if (row.fields.size()>columns.size()) columns.resize(row.fields.size(),em()*4);
        for (size_t i=0;i<row.fields.size();++i) {
            auto& s=row.fields[i];
            float w=displayWidth(s)*em()*.56f;
            columns[i]=std::max(columns[i],std::ceil(w)+24);
        }
    }
    extent=16;
    for (float w:columns) extent+=w;
    horizontal=std::clamp(horizontal,0.f,std::max(0.f,extent-contentWidth()));
    reveal=false;
}

void Window::drawCsv() {
    updateCaret(false);
    float bottom=height-status, lh=lineHeight();
    rect(0,toolbar,gutter,bottom-toolbar,0xf4f7fb);
    target->PushAxisAlignedClip(D2D1::RectF(0,toolbar,width,bottom),D2D1_ANTIALIAS_MODE_ALIASED);
    for (size_t i=0;i<grid.size();++i) {
        auto& [line,row]=grid[i];
        float y=toolbar+lh*i;
        if (!i) rect(0,y,width,lh,0xddeafa);
        else if (i%2==0) rect(gutter,y,width-gutter,lh,0xf6f9fc);
        label(std::to_wstring(line+1),0,y,gutter-10,lh,i?0x61788e:0x14559e,font.Get(),
              DWRITE_TEXT_ALIGNMENT_TRAILING);
        float x=gutter-horizontal;
        target->PushAxisAlignedClip(D2D1::RectF(gutter,y,width,y+lh),D2D1_ANTIALIAS_MODE_ALIASED);
        for (size_t j=0;j<columns.size() && x<width;++j) {
            auto w=columns[j];
            if (x+w>gutter && j<row.fields.size()) {
                if (cellLine==line && cellColumn==j) rect(x,y,w-1,lh,0xbddaff);
                auto s=row.fields[j];
                std::erase(s,L'\r');
                std::replace(s.begin(),s.end(),L'\n',L'↵');
                label(s,x+11,y,w-18,lh,i?0x192e47:0x104e95,font.Get());
            }
            x+=w;
            rect(x-1,y,1,lh,0xdce5ef);
        }
        target->PopAxisAlignedClip();
        if (!i) rect(0,y+lh-1,width,1,0x9abce2);
    }
    rect(gutter-1,toolbar,1,bottom-toolbar,0xcbd9e8);
    target->PopAxisAlignedClip();
}

void Window::selectCell(float x,float y) {
    cellLine.reset();
    invalidate();
    if (x<gutter || y<toolbar || y>=height-status || grid.empty()) return;
    size_t i=size_t((y-toolbar)/lineHeight());
    if (i>=grid.size()) return;
    x+=horizontal-gutter;
    auto& row=grid[i].second;
    for (size_t j=0;j<row.fields.size();++j) {
        if (x<columns[j]) {
            cellLine=grid[i].first;
            cellColumn=j;
            cell=row.fields[j];
            auto& names=grid.front().second.fields;
            header=j<names.size()?names[j]:L"";
            return;
        }
        x-=columns[j];
    }
}

void Window::csvKey(UINT code,bool ctrl) {
    if (ctrl && code=='C' && cellLine) return clipboard(cell);
    switch (code) {
    case VK_PRIOR: scroll(SB_VERT,SB_PAGEUP); break;
    case VK_NEXT: scroll(SB_VERT,SB_PAGEDOWN); break;
    case VK_UP: scroll(SB_VERT,SB_LINEUP); break;
    case VK_DOWN: scroll(SB_VERT,SB_LINEDOWN); break;
    case VK_LEFT: scroll(SB_HORZ,SB_LINELEFT); break;
    case VK_RIGHT: scroll(SB_HORZ,SB_LINERIGHT); break;
    case VK_HOME: scroll(ctrl?SB_VERT:SB_HORZ,SB_TOP); break;
    case VK_END: scroll(ctrl?SB_VERT:SB_HORZ,SB_BOTTOM); break;
    }
}
}
