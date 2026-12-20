#include "core/document.hpp"
#include <winioctl.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <random>

using namespace gp;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("line " + std::to_string(__LINE__) + ": " #x); } while (0)

namespace {
struct Fixture {
    wchar_t path[MAX_PATH]{};
    explicit Fixture(std::string_view s, Offset offset = 0) {
        CHECK(GetTempFileNameW(L"build", L"gpt", 0, path));
        HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, nullptr, TRUNCATE_EXISTING, 0, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        DWORD n;
        if (offset) {
            CHECK(DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &n, nullptr));
            LARGE_INTEGER p{};
            p.QuadPart = offset;
            CHECK(SetFilePointerEx(h, p, nullptr, FILE_BEGIN));
        }
        if (!s.empty()) CHECK(WriteFile(h,s.data(),DWORD(s.size()),&n,nullptr) && n == s.size());
        CHECK(CloseHandle(h));
    }
    ~Fixture() { DeleteFileW(path); }
};

template<class F> void rejects(F fn) {
    try { fn(); } catch (const std::exception&) { return; }
    throw std::runtime_error("expected failure");
}

std::string disk(const wchar_t* path) {
    MappedFile f;
    f.open(path);
    MappedFile::Window view(f);
    return std::string(view.at(0));
}

void differential() {
    std::mt19937_64 rng(0xcafe4096);
    std::string ref = "initial\nsource\nincluding";
    ref.push_back('\0');
    Fixture file(ref);
    MappedFile src;
    src.open(file.path);
    MappedFile::Window view(src);
    PieceTable table(view,src.size());
    LineIndex lines(src,view,1);
    struct Change { size_t pos; std::string before, after; };
    std::vector<Change> undo, redo;
    unsigned edits = 0, undos = 0, redos = 0;
    for (int i = 0; i < 100000; ++i) {
        auto op = rng()%100;
        if (op >= 85 && redo.empty()) op = 60;
        if (op >= 60 && op < 85 && undo.empty()) op = 0;
        if (op < 60) {
            size_t pos = rng()%(ref.size()+1);
            if (i%13 == 0) pos = 0;
            if (i%19 == 0) pos = ref.size();
            size_t del = std::min<size_t>(rng()%19,ref.size()-pos);
            std::string s(rng()%14,0);
            if (!del && s.empty()) s.push_back(0);
            for (char& c : s) c = rng()%8 ? char(rng()) : '\n';
            undo.push_back({pos,ref.substr(pos,del),s});
            redo.clear();
            ref.replace(pos,del,s);
            table.replace(pos,del,s);
            ++edits;
        } else if (op < 85) {
            CHECK(table.undo() == !undo.empty());
            if (!undo.empty()) {
                auto& e = undo.back();
                ref.replace(e.pos,e.after.size(),e.before);
                redo.push_back(std::move(e));
                undo.pop_back();
                ++undos;
            }
        } else {
            CHECK(table.redo() == !redo.empty());
            if (!redo.empty()) {
                auto& e = redo.back();
                ref.replace(e.pos,e.before.size(),e.after);
                undo.push_back(std::move(e));
                redo.pop_back();
                ++redos;
            }
        }
        CHECK(table.size() == ref.size());
        CHECK(table.read(0,table.size()) == ref);
        size_t at = rng()%(ref.size()+1);
        auto n = std::count(ref.begin(),ref.begin()+at,'\n');
        CHECK(table.lineOf(at,lines) == Offset(n));
        CHECK(table.lineStart(n,lines) == (n ? ref.rfind('\n',at-1)+1 : 0));
        CHECK(!table.lineStart(UINT64_MAX,lines));
    }
    CHECK(edits + undos + redos == 100000);
    CHECK(edits && undos && redos);
    rejects([&]{ table.replace(1,UINT64_MAX,""); });
    rejects([&]{ table.read(UINT64_MAX,1); });
    std::printf("100000 differential steps, %u edits, %u undo, %u redo, 0 mismatches\n",
                edits, undos, redos);
}

void encodings() {
    using enum Encoding;
    CHECK(detect("").encoding == utf8);
    CHECK(detect("\xef\xbb\xbf" "abc").bom == 3);
    CHECK(detect("\xff\xfe").encoding == utf16le);
    CHECK(detect(encode(L"a,b,中文",utf16le)).encoding == utf16le);
    CHECK(detect(encode(L"中文测试",gbk)).encoding == gbk);
    CHECK(detect(encode(L"\U0001f600",gb18030)).encoding == gb18030);
    for (auto e : {utf8,gbk,gb18030,utf16le}) {
        std::wstring glyph = e == gbk ? L"中" : L"\U0001f600";
        auto full = encode(glyph,e);
        CHECK(decode(full,e) == glyph);
        for (size_t j = 1; j < full.size(); ++j) {
            auto cut = full.substr(0,j);
            CHECK(decode(cut,e,true).empty());
            rejects([&]{ decode(cut,e); });
        }
        auto bom = e == utf16le ? "\xff\xfe" : e == utf8 ? "\xef\xbb\xbf" : "";
        auto s = bom + encode(L"甲," + glyph + L"\r\n乙\n",e);
        Fixture f(s);
        Document doc(f.path, Format{e,unsigned(std::strlen(bom))});
        auto at = std::strlen(bom) + encode(L"甲,",e).size();
        for (size_t j = 1; j < full.size(); ++j)
            rejects([&]{ doc.replace(at+j,0,L"X"); });
        CHECK(doc.viewport(0,5).at(0) == L"甲,"+glyph);
        CHECK(doc.viewport(0,5).size() == 3);
        doc.replace(at,full.size(),L"新\n行");
        CHECK(doc.lineOf(doc.size()) == 3);
        CHECK(doc.viewport(1,1).at(0) == L"行");
        CHECK(doc.undo() && doc.lineOf(doc.size()) == 2);
        CHECK(doc.redo());
        doc.save();
        CHECK(disk(f.path) == bom + encode(L"甲,新\n行\r\n乙\n",e));
        CHECK(doc.viewport(2,1).at(0) == L"乙");
    }
    rejects([&]{ decode("\x80",utf8,true); });
    rejects([&]{ decode("\xc0\x80",utf8); });
    rejects([&]{ decode("\xed\xa0\x80",utf8); });
    rejects([&]{ decode("\x81\x30",gbk); });
    rejects([&]{ encode(L"\U0001f600",gbk); });
    std::puts("encoding, clipping, text boundaries, byte-exact saves passed");
}

void saving() {
    Fixture f("");
    Document d(f.path);
    CHECK(d.size() == 0 && d.viewport(0,2).at(0).empty());
    CHECK(!d.undo() && !d.redo());
    d.replace(0,0,L"abc\n测试");
    d.save();
    auto before = disk(f.path);
    CHECK(before == encode(L"abc\n测试",Encoding::utf8));
    HANDLE lock = CreateFileW(f.path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE);
    d.replace(0,3,L"new");
    rejects([&]{ d.save(); });
    CHECK(disk(f.path) == before);
    CHECK(d.table().modified() && d.viewport(0,1).at(0) == L"new");
    CHECK(d.undo() && d.table().read(0,d.size()) == before);
    CHECK(d.redo());
    CHECK(CloseHandle(lock));
    d.save();
    CHECK(disk(f.path) == encode(L"new\n测试",Encoding::utf8));
    d.replace(0,d.size(),L"");
    d.save();
    CHECK(!d.size() && disk(f.path).empty());
    std::puts("empty file, locked replacement recovery and retry passed");
}

void large() {
    constexpr Offset edge = 1ull << 32;
    Fixture f("ab\ncd\n",edge-2);
    Document d(f.path, Format{Encoding::utf8});
    CHECK(d.size() == edge+4);
    CHECK(d.table().read(edge-2,6) == "ab\ncd\n");
    d.replace(edge+1,2,L"中文\nB");
    CHECK(d.table().read(edge+1,8) == encode(L"中文\nB",Encoding::utf8));
    CHECK(d.viewport(0,1,32).at(0).size() == 32);
    d.wait();
    CHECK(d.lineStart(1) == edge+1 && d.lineStart(2) == edge+8);
    CHECK(d.lineOf(d.size()) == 3);
    CHECK(d.undo() && d.lineOf(d.size()) == 2);
    d.replace(0,edge+1,L"");
    CHECK(d.table().read(0,d.size()) == "cd\n");
    CHECK(d.undo() && d.size() == edge+4);
    std::puts("sparse >4 GiB, window crossing, long line, large deletion passed");
}

void anchors() {
    std::string s;
    for (int i = 0; i < 120000; ++i) s += "1234567\n";
    Fixture f(s);
    Document d(f.path);
    CHECK(d.lineStart(200) == 1600);
    d.replace(800,8,L"\n\n");
    d.wait();
    for (Offset i = 1024; i <= 120001; i += 239) {
        CHECK(d.lineStart(i) == (i-1)*8-6);
        CHECK(d.lineOf((i-1)*8-6) == i);
    }
    CHECK(d.undo() && d.lineStart(120000) == 960000);
    d.replace(0,0,L"new\n");
    d.save();
    CHECK(d.lineStart(1) == 4);
    std::puts("async anchors and edited line numbers passed");
}

void clipping() {
    using enum Encoding;
    for (auto e : {utf8,gbk,gb18030,utf16le}) {
        auto glyph = e == gbk ? L"中" : L"\U0001f600";
        auto prefix = encode(L"A",e);
        auto s = prefix + encode(glyph,e) + encode(L"\r\nB",e);
        Fixture f(s);
        Document d(f.path, Format{e});
        auto rows = d.viewport(0,2,prefix.size()+encode(glyph,e).size()-1);
        CHECK(rows.size() == 2 && rows[0] == L"A" && rows[1] == L"B");
        CHECK(d.lineOf(d.size()) == 1);
    }
    Fixture f(std::string(300000,'a')+"\nend");
    Document d(f.path, Format{gb18030});
    d.replace(200000,1,L"界");
    CHECK(d.table().read(200000,2) == encode(L"界",gb18030));
    d.wait();
    CHECK(d.lineStart(1) == 300002);
    std::puts("long multibyte boundaries and clipped viewports passed");
}
}

int wmain() {
    try {
        differential();
        encodings();
        saving();
        anchors();
        clipping();
        large();
        std::puts("ALL TESTS PASSED");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"FAIL: %s\n",e.what());
        return 1;
    }
}
