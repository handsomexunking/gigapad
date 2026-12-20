#include "editor.hpp"
#include "core/csv_view.hpp"

namespace gp::ui {
namespace {
bool low(wchar_t c) { return c >= 0xdc00 && c <= 0xdfff; }
size_t scalarIndex(std::wstring_view text, size_t column) {
    size_t i = 0;
    while (column && i < text.size()) {
        ++i;
        if (i < text.size() && low(text[i])) ++i;
        --column;
    }
    return i;
}
}

Offset Row::byteAt(size_t i) const {
    if (i >= text.size()) return limit;
    if (i && low(text[i])) --i;
    return base + encode(std::wstring_view(text).substr(0,i),encoding).size();
}

size_t Row::index(Offset byte, const Document& doc) const {
    if (byte <= base) return 0;
    if (byte >= limit) return text.size();
    return decode(doc.table().read(base,byte-base),encoding).size();
}

Editor::Editor(const std::wstring& path,std::optional<Format> forced) : doc(path,forced) {
    sel = {first(),first()};
    detectNewline();
}

void Editor::detectNewline() {
    auto unit=doc.format().unit();
    auto bytes=doc.table().read(first(),std::min<Offset>(65536,doc.size()-first()));
    unsigned crlf=0,lf=0;
    bool firstCR=false;
    for (size_t i=0;i+unit<=bytes.size() && crlf+lf<200;i+=unit) {
        if (bytes[i]!='\n' || (unit==2 && bytes[i+1])) continue;
        bool cr=i && bytes[i-unit]=='\r' && (unit==1 || !bytes[i-1]);
        if (!lf && !crlf) firstCR=cr;
        if (cr) ++crlf;
        else ++lf;
    }
    mixed=lf && crlf;
    newline=lf>crlf || (mixed && lf==crlf && !firstCR)?L"\n":L"\r\n";
}
const wchar_t* Editor::newlineLabel() const {
    if (mixed) return newline.size()==1?L"Mixed (LF)":L"Mixed (CRLF)";
    return newline.size()==1?L"LF":L"CRLF";
}
std::wstring Editor::normalizePaste(std::wstring_view text) const {
    std::wstring s;
    s.reserve(text.size());
    for (size_t i=0;i<text.size();++i) {
        if (text[i]=='\r' || text[i]=='\n') {
            if (text[i]=='\r' && i+1<text.size() && text[i+1]=='\n') ++i;
            s+=newline;
        } else s+=text[i];
    }
    return s;
}

Row Editor::row(Offset line, std::optional<Offset> focus) const {
    auto fmt = doc.format();
    Offset unit = fmt.unit();
    auto start = line ? doc.lineStart(line).value() : first();
    auto next = doc.lineStart(line+1);
    Offset end = next ? *next-unit : doc.size();
    if (next && end >= start+unit && doc.table().read(end-unit,unit) == encode(L"\r",fmt.encoding))
        end -= unit;
    // Never decode a whole oversized record. Recenter the slice only as the
    // caret approaches its edge. All slicing stays on character boundaries.
    Offset base = start;
    if (focus && *focus > start+12288) {
        base = std::min(*focus,end)-2048;
        while (base < *focus) {
            try { doc.checkBoundary(base); break; }
            catch (const std::invalid_argument&) { base += unit; }
        }
    }
    auto bytes = doc.table().read(base,std::min<Offset>(16384,end-base));
    // The worker may not have published the next LF yet.
    if (!next) {
        for (size_t i=0;i+unit<=bytes.size();i+=unit) {
            if (bytes[i]=='\n' && (unit==1 || !bytes[i+1])) {
                next = base+i+unit;
                end = base+i;
                if (i >= unit && bytes[i-unit]=='\r' && (unit==1 || !bytes[i-1])) end -= unit;
                bytes.resize(end-base);
                break;
            }
        }
    }
    bool clipped = bytes.size() < end-base;
    auto text = decode(bytes,fmt.encoding,clipped);
    Offset limit = clipped ? base+encode(text,fmt.encoding).size() : end;
    return {start,end,next.value_or(end),base,limit,std::move(text),fmt.encoding};
}

void Editor::place(Offset p, bool extend) {
    box.reset();
    goal_.reset();
    sel.caret = p;
    if (!extend) sel.anchor = p;
}

void Editor::navigate(UINT key, unsigned page, bool extend, bool ctrl) {
    auto p = sel.caret;
    if (!extend && !sel.empty() && (key == VK_LEFT || key == VK_RIGHT))
        return place(key==VK_LEFT ? sel.first() : sel.last());
    if (ctrl && (key==VK_HOME || key==VK_END))
        return place(key==VK_HOME ? first() : doc.size(),extend);
    auto line = doc.lineOf(p);
    if (!line) return;
    auto r = row(*line,p);
    auto i = r.index(p,doc);
    switch (key) {
    case VK_LEFT:
        if (p == r.start) p = *line ? row(*line-1).end : first();
        else if (i) p = r.byteAt(i-1);
        break;
    case VK_RIGHT:
        if (p == r.end) p = r.after;
        else if (i < r.text.size()) {
            ++i;
            if (i < r.text.size() && low(r.text[i])) ++i;
            p = r.byteAt(i);
        }
        break;
    case VK_HOME: p = r.start; break;
    case VK_END:
        // Unknown end of an unindexed long record must never select or delete
        // the rest of the file as if it were a single line.
        if (r.limit<r.end && r.end==doc.size() && !doc.lineOf(doc.size())) return;
        p = r.end;
        break;
    case VK_UP: case VK_DOWN: case VK_PRIOR: case VK_NEXT: {
        Offset step = key==VK_UP || key==VK_DOWN ? 1 : page;
        Offset dst = key==VK_UP || key==VK_PRIOR ? *line-std::min(step,*line)
                                                 : std::min(*line+step,doc.indexedLines()-1);
        if (!goal_) goal_ = i-std::count_if(r.text.begin(),r.text.begin()+i,low);
        auto target = row(dst);
        sel.caret = target.byteAt(scalarIndex(target.text,*goal_));
        if (!extend) sel.anchor = sel.caret;
        return;
    }
    default: return;
    }
    place(p,extend);
}

void Editor::insert(std::wstring_view text) {
    if (sel.empty() && text.empty()) return;
    auto pos = sel.first(), length = sel.last()-pos, oldSize = doc.size();
    if (cursor_ == history_.capacity()) history_.reserve(2*cursor_+64);
    doc.replace(pos,length,text);
    auto newPos = pos + (doc.size() - (oldSize-length));
    history_.resize(cursor_);
    history_.push_back({sel,{newPos,newPos}});
    ++cursor_;
    place(newPos);
}

void Editor::erase(bool back) {
    Selection previous = sel;
    if (sel.empty()) navigate(back ? VK_LEFT : VK_RIGHT,1,true,false);
    if (sel.empty()) return;
    try { insert({}); }
    catch (...) { sel = previous; throw; }
    history_[cursor_-1].before = previous;
}

void Editor::undo(bool redo) {
    box.reset();
    if (redo ? doc.redo() : doc.undo()) {
        sel = redo ? history_[cursor_++].after : history_[--cursor_].before;
        goal_.reset();
    }
}

namespace {
size_t columnIndex(std::wstring_view s,size_t target,bool ceil) {
    size_t col=0,i=0;
    while (i<s.size()) {
        size_t end=i+1;
        if (end<s.size() && low(s[end])) ++end;
        size_t advance=s[i]==L'\t'?4-col%4:displayWidth(s.substr(i,end-i));
        if (advance && col>=target) break;
        if (col+advance>target && !ceil) break;
        col+=advance;
        i=end;
    }
    return i;
}
void guard(const Box& b) {
    if (b.last()-b.first()>=MAX_COLUMN_EDIT_LINES)
        throw std::length_error("Column selection exceeds 20,000 lines");
}
}
std::pair<size_t,size_t> Box::range(std::wstring_view s) const {
    auto a=columnIndex(s,left(),false);
    return {a,x==column?a:columnIndex(s,right(),true)};
}
void Editor::extendBox(UINT key) {
    if (!box) {
        auto r=row(current(),sel.caret);
        if (r.base!=r.start) throw std::length_error("Column outside 16 KiB slice");
        auto x=displayWidth(std::wstring_view(r.text).substr(0,r.index(sel.caret,doc)));
        box=Box{current(),current(),x,x};
    }
    Box b=*box;
    if (key==VK_UP && b.line) --b.line;
    if (key==VK_DOWN && b.line+1<doc.indexedLines()) ++b.line;
    if (key==VK_LEFT && b.column) --b.column;
    if (key==VK_RIGHT && b.column<32768) ++b.column;
    guard(b);
    auto r=row(b.line);
    place(r.byteAt(columnIndex(r.text,b.column,b.column>b.x)));
    box=b;
}
std::wstring Editor::columnCopy() const {
    auto b=box.value();
    guard(b);
    std::wstring out;
    for (auto line=b.first();line<=b.last();++line) {
        auto r=row(line);
        if (r.limit!=r.end) throw std::length_error("Column row exceeds 16 KiB");
        auto [a,z]=b.range(r.text);
        if (line!=b.first()) out+=L"\r\n";
        out.append(r.text,a,z-a);
        if (out.size()>4*1024*1024) throw std::length_error("Column copy exceeds 8 MiB");
    }
    return out;
}
void Editor::columnEdit(std::wstring_view text,int eraseDirection) {
    auto b=box.value();
    guard(b);
    std::vector<std::wstring_view> values;
    for (;;) {
        auto split=text.find_first_of(L"\r\n");
        values.push_back(text.substr(0,split));
        if (values.size()>MAX_COLUMN_EDIT_LINES) throw std::length_error("Column paste exceeds 20,000 lines");
        if (split==text.npos) break;
        text.remove_prefix(split+(text.substr(split).starts_with(L"\r\n")?2:1));
        if (text.empty()) break;
    }
    if (values.size()>1 && values.size()!=b.last()-b.first()+1)
        throw std::invalid_argument("Paste one line or exactly one per selected row");
    std::vector<Splice> edits;
    size_t added=0;
    for (auto line=b.first();line<=b.last();++line) {
        auto r=row(line);
        if (r.limit!=r.end) throw std::length_error("Column row exceeds 16 KiB");
        auto [a,z]=b.range(r.text);
        std::wstring_view value=values[values.size()==1?0:line-b.first()];
        if (b.left()==b.right() && eraseDirection) {
            if (eraseDirection<0 && a && displayWidth(r.text)>=b.left()) {
                --a;
                if (a && low(r.text[a])) --a;
            }
            if (eraseDirection>0 && z<r.text.size()) {
                ++z;
                if (z<r.text.size() && low(r.text[z])) ++z;
            }
        }
        if (a==z && value.empty()) continue;
        auto width=displayWidth(r.text);
        std::wstring padded(!value.empty() && width<b.left()?b.left()-width:0,L' ');
        padded+=value;
        auto bytes=encode(padded,r.encoding);
        added+=bytes.size();
        if (added>16*1024*1024) throw std::length_error("Column insertion exceeds 16 MiB");
        edits.push_back({r.byteAt(a),r.byteAt(z),std::move(bytes)});
    }
    if (edits.empty()) return;
    if (cursor_==history_.capacity()) history_.reserve(2*cursor_+64);
    doc.replaceMany(edits);
    auto p=edits.front().begin+edits.front().bytes.size();
    history_.resize(cursor_);
    history_.push_back({sel,{p,p}});
    ++cursor_;
    place(p);
    auto col=b.left()+displayWidth(values.front());
    if (eraseDirection<0 && b.left()==b.right() && col) --col;
    box=Box{b.first(),b.last(),col,col};
}

void Editor::saved() {
    box.reset();
    history_.clear();
    cursor_ = 0;
}
}
