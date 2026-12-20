#include "gui/editor.hpp"
#include <chrono>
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

void exportCases(Format fmt) {
    auto cp=fmt.encoding;
    auto bytes=[&](std::wstring_view data) {return encode(data,cp);};
    std::wstring bom=fmt.bom?L"\ufeff":L"";
    std::wstring head=L"hit,名字,hit\r\n",skip=L"no,名字\n";
    std::wstring huge=std::wstring(630001,L'甲')+L"hit,hit\r\n";
    std::wstring last=L"hi尾部";
    auto source=dir+L"\\s"+std::to_wstring(unsigned(cp))+L"-"+std::to_wstring(fmt.bom)+L".csv";
    auto dest=source+L".out";
    auto original=bytes(bom+head+skip+huge+last);
    create(source,original);
    Document doc(source,fmt);
    auto pos=doc.size()-bytes(L"尾部").size();
    doc.replace(pos,0,L"t");
    auto edited=read(doc);
    Search s(doc,{L"hit",true});
    s.wait();
    CHECK(s.count()==5);
    Output plan;
    plan.exportLines=true;
    plan.header=true;
    plan.hits=&s;
    plan.path=source;
    WriteState status;
    try { doc.write(plan,status); CHECK(false); } catch (const std::invalid_argument&) {}
    plan.path=source+L".alias";
    CHECK(CreateHardLinkW(plan.path.c_str(),source.c_str(),nullptr));
    try { doc.write(plan,status); CHECK(false); } catch (const std::invalid_argument&) {}
    plan.path=dest;
    auto expected=bytes(bom+head+huge+L"hit尾部");
    try { doc.write(plan,status,1); CHECK(false); } catch (const SpaceError& err) {
        CHECK(err.need==expected.size()+(16ull<<20));
    }
    noTemp();
    CHECK(doc.write(plan,status));
    CHECK(status.lines==3 && status.bytes==expected.size() && status.percent==100);
    verify(dest,expected);
    auto locked=CreateFileW(dest.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    CHECK(locked!=INVALID_HANDLE_VALUE);
    try { doc.write(plan,status); CHECK(false); } catch (const std::system_error&) {}
    CHECK(CloseHandle(locked));
    verify(dest,expected);
    noTemp();
    plan.header=false;
    CHECK(doc.write(plan,status));
    verify(dest,expected);
    Search tail(doc,{L"尾部",true});
    tail.wait();
    plan.hits=&tail;
    CHECK(doc.write(plan,status) && status.lines==1);
    verify(dest,bytes(bom+L"hit尾部"));
    plan.header=true;
    CHECK(doc.write(plan,status) && status.lines==2);
    verify(dest,bytes(bom+head+L"hit尾部"));
    Search spanning(doc,{L"hit\r\nno",true});
    spanning.wait();
    plan.hits=&spanning;
    CHECK(doc.write(plan,status) && status.lines==2);
    verify(dest,bytes(bom+head+skip));
    CHECK(read(doc)==edited && doc.path()==source && doc.undo() && read(doc)==original);
    try { doc.write(plan,status); CHECK(false); } catch (const std::invalid_argument&) {}
    verify(source,original);
    noTemp();
}

void lineCases(Format fmt) {
    auto cp=fmt.encoding;
    auto path=dir+L"\\lf"+std::to_wstring(unsigned(cp))+L"-"+std::to_wstring(fmt.bom);
    std::wstring bom=fmt.bom?L"\ufeff":L"";
    std::wstring prefix=L"中\n甲\r\n乙\n";
    // Place CR at the last complete unit of a processing block.
    size_t padding=(262144-encode(prefix,cp).size())/fmt.unit()-1;
    std::wstring text=prefix+std::wstring(padding,L'x')+L"\r\n尾\r字";
    std::wstring lf=L"中\n甲\n乙\n"+std::wstring(padding,L'x')+L"\n尾\r字";
    std::wstring crlf=L"中\r\n甲\r\n乙\r\n"+std::wstring(padding,L'x')+L"\r\n尾\r字";
    auto original=encode(bom+text,cp);
    create(path,original);
    Editor e(path,fmt);
    CHECK(e.mixed && e.newline==L"\n" && std::wstring_view(e.newlineLabel())==L"Mixed (LF)");
    Output o;
    o.eol=Eol::lf;
    WriteState state;
    CHECK(e.doc.write(o,state));
    verify(path,encode(bom+lf,cp));
    e.detectNewline();
    CHECK(!e.mixed && e.newline==L"\n");
    o.eol=Eol::crlf;
    o.path=path+L".crlf";
    CHECK(e.doc.write(o,state));
    verify(path,encode(bom+lf,cp));
    verify(o.path,encode(bom+crlf,cp));
    e.detectNewline();
    CHECK(!e.mixed && e.newline==L"\r\n");
    o.eol=Eol::lf;
    CHECK(e.doc.write(o,state));
    verify(o.path,encode(bom+lf,cp));
    Editor blank;
    CHECK(blank.newline==L"\r\n");
    blank.insert(L"x\nz\r\ny\r\n");
    blank.detectNewline();
    CHECK(blank.mixed && blank.newline==L"\r\n");
    blank.insert(blank.normalizePaste(L"A\nB\r\nC\rD"));
    CHECK(read(blank.doc).ends_with("A\r\nB\r\nC\r\nD"));
    noTemp();
}
void large() {
    using Clock=std::chrono::steady_clock;
    auto path=dir+L"\\two-gib.csv";
    auto dest=dir+L"\\hits.csv";
    std::string yes="needle,杭州,needle,",no="other,上海,other,";
    for (auto p:{&yes,&no}) { p->resize(126,'x'); *p+="\r\n"; }
    std::string packet=no+yes+no+no,expected=yes;
    for (int i=0;i<11;++i) { packet+=packet; expected+=expected; }
    create(path,packet,2048);
    Document d(path);
    CHECK(d.size()==2ull<<30);
    auto start=Clock::now();
    Search s(d,{L"needle",true});
    s.wait();
    auto found=Clock::now();
    CHECK(s.count()==8388608);
    Output plan;
    plan.path=dest;
    plan.exportLines=true;
    plan.hits=&s;
    WriteState state;
    CHECK(d.write(plan,state));
    auto end=Clock::now();
    CHECK(state.lines==4194304 && state.bytes==536870912 && state.percent==100);
    PROCESS_MEMORY_COUNTERS m{};
    CHECK(GetProcessMemoryInfo(GetCurrentProcess(),&m,sizeof m));
    CHECK(m.PeakWorkingSetSize<60*1024*1024);
    verify(dest,expected,2048);
    std::printf("2 GiB UTF-8, %llu hits -> %llu lines, %llu B, search %.3f s, export %.3f s, total %.3f s, peak WS %zu B\n",
        (unsigned long long)s.count(),(unsigned long long)state.lines,(unsigned long long)state.bytes,
        std::chrono::duration<double>(found-start).count(),std::chrono::duration<double>(end-found).count(),
        std::chrono::duration<double>(end-start).count(),m.PeakWorkingSetSize);
    WriteState cancel;
    // Cancel in the actual write phase, after the sizing pass and preflight.
    plan.path=dir+L"\\cancelled.csv";
    std::jthread stopper([&](std::stop_token stop){
        while (!stop.stop_requested() && cancel.percent<48) Sleep(1);
        cancel.cancel=true;
    });
    CHECK(!d.write(plan,cancel));
    stopper.join();
    CHECK(cancel.percent>=48 && cancel.percent<100);
    CHECK(GetFileAttributesW(plan.path.c_str())==INVALID_FILE_ATTRIBUTES);
    noTemp();
    verify(path,packet,2048);
    std::printf("Cancelled at %u%% during output; original verified, 0 partial files\n",cancel.percent.load());
}
}
int wmain(int argc,wchar_t** argv) {
    try {
        CHECK(argc==2);
        dir=absolutePath(argv[1]);
        for (Format f:std::vector<Format>{{Encoding::utf8},{Encoding::utf8,3},{Encoding::gbk},
                        {Encoding::gb18030},{Encoding::utf16le,2}}) {
            exportCases(f);
            lineCases(f);
        }
        std::puts("BOM, dedup, header, aliases, unsaved spans, huge rows, EOL samples and conversion passed");
        large();
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr,"Stage 5.5 failed: %s\n",ex.what());
        return 1;
    }
}
