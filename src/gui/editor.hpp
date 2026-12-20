#pragma once
#include "core/document.hpp"
#include <algorithm>

namespace gp::ui {
struct Selection {
    Offset anchor = 0, caret = 0;
    Offset first() const { return std::min(anchor,caret); }
    Offset last() const { return std::max(anchor,caret); }
    bool empty() const { return anchor == caret; }
};

struct Row {
    Offset start, end, after; // content bounds and next line start
    Offset base, limit;      // safe byte boundaries of the rendered slice
    std::wstring text;
    Encoding encoding;
    Offset byteAt(size_t utf16) const;
    size_t index(Offset byte, const Document& doc) const;
};

constexpr Offset MAX_COLUMN_EDIT_LINES=20000;
struct Box {
    Offset anchor,line;
    size_t x,column;
    Offset first() const { return std::min(anchor,line); }
    Offset last() const { return std::max(anchor,line); }
    size_t left() const { return std::min(x,column); }
    size_t right() const { return std::max(x,column); }
    std::pair<size_t,size_t> range(std::wstring_view text) const;
};
class Editor {
    struct Change { Selection before, after; };
    std::vector<Change> history_;
    size_t cursor_ = 0;
    std::optional<size_t> goal_;
public:
    Document doc;
    Selection sel;
    std::wstring newline = L"\r\n";
    bool mixed=false;
    void detectNewline();
    const wchar_t* newlineLabel() const;
    std::wstring normalizePaste(std::wstring_view text) const;
    std::optional<Box> box;
    explicit Editor(const std::wstring& path={},std::optional<Format> forced={});
    void extendBox(UINT key);
    std::wstring columnCopy() const;
    void columnEdit(std::wstring_view text,int eraseDirection=0);
    Offset first() const { return doc.format().bom; }
    Offset current() const { return doc.lineOf(sel.caret).value_or(doc.indexedLines()-1); }
    Row row(Offset line, std::optional<Offset> focus = {}) const;
    void place(Offset p, bool extend = false);
    void navigate(UINT key, unsigned page, bool extend, bool ctrl);
    void insert(std::wstring_view text);
    void erase(bool back);
    void undo(bool redo);
    void saved();
    bool canUndo() const { return cursor_ != 0; }
    bool canRedo() const { return cursor_ < history_.size(); }
};
}
