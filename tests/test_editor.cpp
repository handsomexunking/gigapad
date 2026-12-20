#include "gui/editor.hpp"
#include <cstdio>

using namespace gp;
using namespace gp::ui;
#define REQUIRE(x) do { if (!(x)) throw std::runtime_error(std::to_string(__LINE__) + ": " #x); } while(0)

namespace {
struct Sample {
    wchar_t path[MAX_PATH]{};
    explicit Sample(const std::string& data) {
        REQUIRE(GetTempFileNameW(L"build",L"edt",0,path));
        auto f=_wfopen(path,L"wb");
        REQUIRE(f);
        REQUIRE(fwrite(data.data(),1,data.size(),f)==data.size());
        REQUIRE(!fclose(f));
    }
    ~Sample() { DeleteFileW(path); }
};
void exercise(Encoding enc) {
    std::wstring glyph=enc==Encoding::gbk ? L"字" : L"\U0001f600";
    auto bom=enc==Encoding::utf16le ? "\xff\xfe" : enc==Encoding::utf8 ? "\xef\xbb\xbf" : "";
    std::wstring original=L"中文"+glyph+L"\r\nabc\r\n";
    Sample sample(bom+encode(original,enc));
    Editor e(sample.path);
    e.doc.wait();
    REQUIRE(e.doc.format().encoding==enc);
    REQUIRE(e.doc.indexedLines()==3);
    REQUIRE(e.newline==L"\r\n");
    auto go=[&](UINT key,bool extend=false){ e.navigate(key,2,extend,false); };
    go(VK_RIGHT);
    go(VK_RIGHT);
    Offset pos=e.sel.caret;
    go(VK_RIGHT,true);
    REQUIRE(e.sel.last()-e.sel.first()==encode(glyph,enc).size());
    e.insert(L"“新”");
    REQUIRE(e.row(0).text==L"中文“新”");
    e.undo(false);
    REQUIRE(e.sel.first()==pos && !e.sel.empty());
    e.undo(true);
    REQUIRE(!e.canRedo() && e.sel.empty());
    e.undo(false);
    go(VK_LEFT);
    REQUIRE(e.sel.caret==pos);
    e.erase(false);
    REQUIRE(e.row(0).text==L"中文");
    e.erase(false);
    REQUIRE(e.doc.indexedLines()==2 && e.row(0).text==L"中文abc");
    e.undo(false);
    go(VK_RIGHT);
    REQUIRE(e.sel.caret==e.row(1).start);
    e.erase(true);
    REQUIRE(e.doc.indexedLines()==2 && e.sel.caret==pos);
    e.undo(false);
    go(VK_END);
    go(VK_UP);
    REQUIRE(e.sel.caret==pos);
    go(VK_NEXT);
    REQUIRE(e.sel.caret==e.doc.size());
    go(VK_PRIOR);
    REQUIRE(e.sel.caret==pos);
    e.place(e.first());
    e.place(e.doc.size(),true);
    e.insert(L"新行\r\n");
    REQUIRE(e.doc.indexedLines()==2 && e.row(0).text==L"新行" && e.row(1).text.empty());
    e.undo(false);
    REQUIRE(e.doc.indexedLines()==3);
    e.insert(L"恢复");
    REQUIRE(!e.canRedo());
    e.doc.save();
    e.saved();
    REQUIRE(!e.canUndo() && e.row(0).text==L"恢复");
}
}

int wmain() {
    try {
        for (auto enc:{Encoding::utf8,Encoding::gbk,Encoding::gb18030,Encoding::utf16le})
            exercise(enc);
        Sample longLine(std::string(65536,'A')+"\n");
        Editor e(longLine.path);
        e.doc.wait();
        e.navigate(VK_END,10,false,false);
        REQUIRE(e.sel.caret==65536 && e.row(0,e.sel.caret).limit==65536);
        e.erase(true);
        REQUIRE(e.sel.caret==65535);
        Sample empty("");
        Editor b(empty.path);
        b.insert(L"中文");
        b.undo(false);
        REQUIRE(b.doc.size()==0 && b.doc.indexedLines()==1);
        std::puts("Editor navigation, selection, four encodings, CRLF, long lines and history passed");
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr,"FAIL: %s\n",ex.what());
        return 1;
    }
}
