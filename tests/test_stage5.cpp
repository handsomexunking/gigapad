#include "gui/editor.hpp"
#include "gui/settings.hpp"
#include "core/csv_view.hpp"
#include "core/search_engine.hpp"
#include <cstdio>
#include <cstring>
#include <psapi.h>

using namespace gp;
using namespace gp::ui;
#define CHECK(test) do { if (!(test)) throw std::runtime_error(std::to_string(__LINE__)+": " #test); } while (0)

namespace {
std::wstring dir;
std::string read(const Document& d) { return d.table().read(0,d.size()); }
void create(const std::wstring& path,std::string_view data,unsigned copies=1) {
    auto h=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr);
    CHECK(h!=INVALID_HANDLE_VALUE);
    DWORD n=0;
    while (copies--) {
        CHECK(WriteFile(h,data.data(),DWORD(data.size()),&n,nullptr) && n==data.size());
    }
    CHECK(CloseHandle(h));
}
void verify(const std::wstring& path,std::string_view data,unsigned copies=1) {
    auto h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,
                       OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    CHECK(h!=INVALID_HANDLE_VALUE);
    DWORD n=0;
    std::string buf(data.size(),0);
    while (copies--) {
        CHECK(ReadFile(h,buf.data(),DWORD(buf.size()),&n,nullptr) && n==data.size());
        CHECK(buf==data);
    }
    char ch;
    CHECK(ReadFile(h,&ch,1,&n,nullptr) && !n);
    CHECK(CloseHandle(h));
}
void noTemp() {
    WIN32_FIND_DATAW data{};
    auto h=FindFirstFileW((dir+L"\\.gp-tmp-*").c_str(),&data);
    CHECK(h==INVALID_HANDLE_VALUE && GetLastError()==ERROR_FILE_NOT_FOUND);
}
void saveTests() {
    auto path=dir+L"\\空 白 🐾.txt";
    Editor e;
    e.insert(L"ab中");
    Output plan;
    plan.path=path;
    WriteState s;
    try { e.doc.write(plan,s,0); CHECK(false); }
    catch (const SpaceError& x) { CHECK(x.need==(16<<20)+5 && !x.available); }
    noTemp();
    CHECK(GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES);
    CHECK(e.doc.write(plan,s));
    e.saved();
    verify(path,"ab中");
    e.place(2);
    e.insert(L"c");
    Search hit(e.doc,{L"bc中",true});
    hit.wait();
    CHECK(hit.count()==1);
    auto m=hit.at(0);
    e.place(m.begin);
    e.place(m.end,true);
    e.insert(L"新");
    CHECK(read(e.doc)=="a新");
    e.undo(false);
    CHECK(read(e.doc)=="abc中");
    e.undo(true);
    CHECK(read(e.doc)=="a新");
    try { e.doc.write({},s,1); CHECK(false); }
    catch (const SpaceError&) {}
    noTemp();
    verify(path,"ab中");
    plan.path=dir+L"\\save as.txt";
    CHECK(e.doc.write(plan,s));
    verify(path,"ab中");
    verify(plan.path,"a新");
    CHECK(!e.doc.changed());
    auto other=dir+L"\\external.txt";
    create(other,"external update");
    // Windows can deny deleting a mapped section. External editors can
    // rename the old file as a backup and put a new file at the old path.
    CHECK(MoveFileExW(plan.path.c_str(),(dir+L"\\backup.txt").c_str(),0));
    CHECK(MoveFileExW(other.c_str(),plan.path.c_str(),MOVEFILE_REPLACE_EXISTING));
    CHECK(e.doc.changed());
    e.doc.replace(0,1,L"X");
    try { e.doc.save(); }
    catch (const std::runtime_error&) {}
    verify(plan.path,"external update");
    CHECK(read(e.doc)=="X新");
    Document blank(L"");
    plan.path=dir+L"\\empty.txt";
    CHECK(blank.write(plan,s));
    verify(plan.path,"");
    std::puts("New, Save As, disk preflight, external replacement, cross-piece edit and undo/redo passed");
}
void formats() {
    std::wstring text(262143,L'x');
    text+=L"中英混排\n二";
    std::wstring path=dir+L"\\encoding.txt";
    create(path,encode(text,Encoding::utf8));
    Document d(path);
    d.wait();
    d.reinterpretAs({Encoding::utf8,3},1);
    CHECK(!d.format().bom && d.viewport(1,1).at(0)==L"二");
    verify(path,encode(text,Encoding::utf8));
    WriteState state;
    Output output;
    for (Format fmt:std::vector<Format>{{Encoding::gbk},{Encoding::gb18030},{Encoding::utf16le,2},
                                        {Encoding::utf8,3},{Encoding::utf8}}) {
        output.convert=fmt;
        CHECK(d.write(output,state));
        auto expected=encode((fmt.bom?L"\ufeff":L"")+text,fmt.encoding);
        verify(path,expected);
        Document forced(path,fmt);
        forced.wait();
        CHECK(forced.viewport(1,1).at(0)==L"二");
        CHECK(read(forced)==expected);
        forced.reinterpretAs(fmt,1);
        CHECK(forced.viewport(1,1).at(0)==L"二");
        verify(path,expected);
    }
    d.replace(0,d.size(),L"汉𠀀😀");
    output.convert=Format{Encoding::gbk};
    try { d.write(output,state); CHECK(false); }
    catch (const LossWarning&) { CHECK(state.losses==2); }
    noTemp();
    verify(path,encode(text,Encoding::utf8));
    output.acceptLoss=true;
    CHECK(d.write(output,state) && state.losses==2);
    verify(path,encode(L"汉??",Encoding::gbk));
    std::puts("Forced encodings, streamed conversion and two confirmed GBK substitutions passed");
}
void selections() {
    for (auto sep:std::wstring_view(L",\t;|")) {
        std::wstring line=L"甲"+std::wstring(1,sep)+L"\"one,;|\t\"\"two\""+sep+L"\r\n";
        CHECK(detectSeparator(line+line)==sep);
        auto r=parseCsv(line,sep);
        CHECK(r.complete && r.fields.size()==3 && r.fields[1]==L"one,;|\t\"two" && r.fields[2].empty());
    }
    Editor e;
    e.insert(L"a中X\nb文Y\nc😂Z");
    auto original=read(e.doc);
    e.box=Box{0,2,1,3};
    CHECK(e.columnCopy()==L"中\r\n文\r\n😂");
    e.columnEdit({},1);
    CHECK(read(e.doc)=="aX\nbY\ncZ");
    e.undo(false);
    CHECK(read(e.doc)==original);
    e.undo(true);
    CHECK(read(e.doc)=="aX\nbY\ncZ");
    e.box=Box{0,2,1,1};
    e.columnEdit(L"汉");
    CHECK(read(e.doc)=="a汉X\nb汉Y\nc汉Z");
    e.undo(false);
    CHECK(read(e.doc)=="aX\nbY\ncZ");
    e.box=Box{0,2,1,1};
    e.columnEdit(L"1\r\n2\r\n3");
    CHECK(read(e.doc)=="a1X\nb2Y\nc3Z");
    e.undo(false);
    CHECK(read(e.doc)=="aX\nbY\ncZ");
    e.box=Box{0,MAX_COLUMN_EDIT_LINES,0,1};
    try { e.columnCopy(); CHECK(false); } catch (const std::length_error&) {}
    try { e.columnEdit(L"z"); CHECK(false); } catch (const std::length_error&) {}
    Editor many;
    std::wstring rows;
    for (int i=0;i<20000;++i) rows+=L"abcd\n";
    many.insert(rows);
    many.box=Box{0,19999,1,3};
    many.columnEdit(L"中");
    CHECK(many.doc.viewport(19999,1).at(0)==L"a中d");
    many.undo(false);
    CHECK(read(many.doc)==encode(rows,Encoding::utf8));
    std::puts("Four separators, quoting, mixed-width copy, column transactions and 20,000-line limit passed");
}
void settings() {
    Settings s;
    s.load(dir,dir);
    s.zoom=130;
    s.theme=2;
    s.rect={5,7,1000,900};
    s.maximized=true;
    for (int i=0;i<12;++i) s.remember(dir+L"\\路径 😀"+std::to_wstring(i));
    s.remember(s.recent.front().substr());
    s.store();
    Settings next;
    next.load(dir,dir);
    CHECK(next.zoom==130 && next.theme==2 && next.maximized && next.rect.right==1000);
    CHECK(next.recent.size()==10 && next.recent==s.recent);
    CHECK(SetFileAttributesW(s.file.c_str(),FILE_ATTRIBUTE_READONLY));
    Settings fallback;
    fallback.load(dir,dir);
    CHECK(fallback.file==dir+L"\\GigaPad\\gigapad.ini");
    fallback.zoom=170;
    fallback.store();
    Settings check;
    check.load(dir,dir);
    CHECK(check.zoom==170);
    CHECK(SetFileAttributesW(s.file.c_str(),FILE_ATTRIBUTE_NORMAL));
    std::puts("Portable INI, Unicode MRU, geometry, zoom, theme and read-only fallback passed");
}
void large() {
    std::wstring path=dir+L"\\large.txt";
    std::string a="needle"+std::string(1017,'x')+"\n";
    std::string b="中文ABC"+std::string(1017,'x')+"\n";
    for (int i=0;i<10;++i) { a+=a; b+=b; }
    constexpr unsigned copies=2048;
    create(path,a,copies);
    Document d(path);
    CHECK(d.size()==2ull<<30);
    Output output;
    output.replacement=L"中文ABC";
    Search first(d,{L"needle",true});
    first.wait();
    CHECK(first.count()==2097152);
    output.hits=&first;
    WriteState state;
    try { d.write(output,state,0); CHECK(false); } catch (const SpaceError& x) {
        CHECK(x.need==b.size()*copies+(b.size()*copies+49)/50);
    }
    noTemp();
    Search second(d,{L"needle",true});
    second.wait();
    output.hits=&second;
    std::jthread cancel([&](std::stop_token stop){
        while (!stop.stop_requested() && state.percent<5) Sleep(1);
        state.cancel=true;
    });
    CHECK(!d.write(output,state));
    cancel.join();
    CHECK(state.percent>=5 && state.percent<100);
    noTemp();
    verify(path,a,copies);
    Search final(d,{L"needle",true});
    final.wait();
    output.hits=&final;
    WriteState done;
    CHECK(d.write(output,done) && done.percent==100);
    CHECK(d.size()==b.size()*copies && !d.undo());
    verify(path,b,copies);
    for (unsigned i=0;i<copies;++i) CHECK(d.table().read(i*b.size(),b.size())==b);
    noTemp();
    PROCESS_MEMORY_COUNTERS counters{};
    CHECK(GetProcessMemoryInfo(GetCurrentProcess(),&counters,sizeof counters));
    std::printf("2 GiB / 2,097,152 hits: cancelled at %u%% and verified every original byte; "
                "committed %llu bytes verified on disk and remap; peak WS %zu\n",
                state.percent.load(),(unsigned long long)d.size(),counters.PeakWorkingSetSize);
}
}
int wmain(int argc,wchar_t** argv) {
    try {
        CHECK(argc==2);
        dir=absolutePath(argv[1]);
        saveTests();
        formats();
        selections();
        settings();
        large();
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr,"Stage 5 failed: %s\n",ex.what());
        return 1;
    }
}
