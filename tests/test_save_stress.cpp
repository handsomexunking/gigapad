#include "core/search_engine.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

using namespace gp;
#define CHECK(cond) do { if (!(cond)) throw std::runtime_error(std::to_string(__LINE__)+": " #cond); } while (0)

namespace gp {
// The disk verifier can be descheduled for longer than an entire scan.
// Bound how far the new index may run ahead, including across a remap.
static std::atomic<bool> holdIndex{false};
void indexCheckpoint(Offset bytes, Offset total, std::stop_token stop) {
    if (bytes < total*3/4) return;
    while (holdIndex && !stop.stop_requested()) Sleep(1);
}
}

namespace {
struct Fixture {
    wchar_t path[MAX_PATH]{};
    explicit Fixture(const std::string& bytes) {
        CHECK(GetTempFileNameW(L"build",L"gps",0,path));
        auto f=_wfopen(path,L"wb");
        CHECK(f && std::fwrite(bytes.data(),1,bytes.size(),f)==bytes.size());
        CHECK(!std::fclose(f));
    }
    ~Fixture() { DeleteFileW(path); }
};

void active(const Document& d,Search& search) {
    auto until=GetTickCount64()+10000;
    while ((!search.scanned() || d.indexed() < 256*1024) && !search.done() && GetTickCount64()<until)
        SwitchToThread();
    CHECK(search.scanned() && search.count()>4096 && !search.done());
    CHECK(d.indexed()>0 && d.indexed()<d.originalSize());
    CHECK(d.indexed()>=256*1024); // beyond the synchronous 200-line prefix
}

void verify(const wchar_t* path,Document& d,const std::string& expected) {
    CHECK(d.originalSize()==expected.size() && d.size()==expected.size());
    CHECK(!d.table().modified() && !d.undo() && !d.redo());
    // Independent disk handle AND the newly mapped table, in full.
    auto f=_wfopen(path,L"rb");
    CHECK(f);
    std::string scratch(256*1024,0);
    for (size_t p=0;p<expected.size();) {
        auto size=std::min(expected.size()-p,scratch.size());
        CHECK(std::fread(scratch.data(),1,size,f)==size);
        CHECK(!std::memcmp(expected.data()+p,scratch.data(),size));
        CHECK(d.table().read(p,size)==std::string_view(expected).substr(p,size));
        p+=size;
    }
    CHECK(std::fgetc(f)==EOF && std::feof(f));
    CHECK(!std::fclose(f));
}

void stress(Encoding enc) {
    std::string expected="a\n";
    for (int i=0;i<23;++i) expected+=expected;
    Fixture file(expected);
    holdIndex=true;
    Document d(file.path, Format{enc});
    for (int round=0;round<18;++round) {
        size_t desired=round%3==0 ? 0 : round%3==1 ? expected.size()/2 : expected.size()-128;
        size_t at=expected.find("a\n",desired);
        CHECK(at!=expected.npos);
        std::wstring text=L"修改"+std::to_wstring(round)+L"\n";
        auto bytes=encode(text,enc);
        Search scan(d,{L"a",true});
        active(d,scan);
        if (round%2) scan.cancel(); // do not wait here: the mutation must do so
        d.replace(at,1,text);
        CHECK(scan.done() && scan.scanned()<expected.size());
        if (round%3==2) {
            // Force a live reader at the save boundary as well as at edit.
            Search second(d,{L"a",true});
            active(d,second);
            d.save();
            CHECK(second.done() && second.scanned()<expected.size());
            second.wait();
        } else {
            CHECK(d.indexed()<d.originalSize());
            d.save();
        }
        scan.wait();
        expected.replace(at,1,bytes);
        verify(file.path,d,expected);
        CHECK(d.lineStart(1)==expected.find('\n')+1);
    }
    holdIndex=false;
    d.wait();
    CHECK(d.indexedLines()==1+size_t(std::count(expected.begin(),expected.end(),'\n')));
    std::printf("CP%u: 18/18 saves, disk and remapped bytes verified, 9 explicit cancels, 6 active at save\n",
                unsigned(enc));
}
}

int wmain(int argc,wchar_t** argv) {
    try {
        if (argc==2) {
            Document d(argv[1]);
            Search s(d,{L"a",true});
            while (s.count()<8192 && !s.done()) Sleep(1);
            CHECK(s.count()>=8192 && s.at(0).begin==0);
            std::puts("SPILLED");
            std::fflush(stdout);
            Sleep(60000);
            return 2;
        }
        stress(Encoding::utf8);
        stress(Encoding::gbk);
        std::puts("36/36 concurrent save cycles passed");
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr,"FAIL: %s\n",ex.what());
        return 1;
    }
}
