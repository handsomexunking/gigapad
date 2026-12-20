#include "core/csv_view.hpp"
#include "core/search_engine.hpp"
#include <cstdio>
#include <psapi.h>
#include <chrono>

using namespace gp;
using Clock=std::chrono::steady_clock;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(std::to_string(__LINE__) + ": " #x); } while (0)

namespace {
struct Sample {
    wchar_t path[MAX_PATH]{};
    explicit Sample(const std::string& data) {
        CHECK(GetTempFileNameW(L"build",L"gp3",0,path));
        auto f=_wfopen(path,L"wb");
        CHECK(f);
        CHECK(fwrite(data.data(),1,data.size(),f)==data.size());
        CHECK(!fclose(f));
    }
    ~Sample() { DeleteFileW(path); }
};
void csv() {
    auto r=parseCsv(L"编码,\"上海,中国\",\"say \"\"hi\"\"\",,\"\",x,\r\n");
    CHECK(r.complete);
    CHECK((r.fields==std::vector<std::wstring>{L"编码",L"上海,中国",L"say \"hi\"",L"",L"",L"x",L""}));
    CHECK(parseCsv(L"").fields.size()==1);
    CHECK(parseCsv(L",,\n").fields.size()==3);
    CHECK(!parseCsv(L"a,\"open").complete);
    CHECK(parseCsv(L"\"a\r\nb\",x\r\n").fields.at(0)==L"a\r\nb");
    CHECK(displayWidth(L"北京AB")==6);
    CHECK(displayWidth(L"A\u0301中\U0001f600")==5);
    CHECK(displayWidth(L"")==0);
    std::puts("CSV quoted fields, empty cells, CRLF and width passed");
}

void cross(Encoding enc) {
    auto bytes=[&](std::wstring_view s){return encode(s,enc);};
    Sample f(bytes(L"前ABcd后\r\nab12后\nAB345后"));
    Document d(f.path,Format{enc});
    auto pos=bytes(L"前AB").size();
    d.replace(pos,0,L"中");
    {
        Search s(d,{L"ab中CD"});
        s.wait();
        CHECK(s.count()==1);
        CHECK((s.at(0)==Match{bytes(L"前").size(),bytes(L"前AB中cd").size()}));
        CHECK(s.scanned()==d.size());
        Search exact(d,{L"ab中CD",true});
        exact.wait();
        CHECK(exact.count()==0);
        Search rx(d,{LR"(ab.([a-z]))",false,true});
        bool failed=false;
        try { rx.wait(); } catch (const std::invalid_argument&) { failed=true; }
        CHECK(failed && rx.failed());
        Search re(d,{LR"(ab.[a-z]{2}后\r\nab\d+后)",false,true});
        re.wait();
        CHECK(re.count()==1 && re.at(0).begin==bytes(L"前").size());
        Search lines(d,{LR"(^ab[0-9]+后$)",false,true});
        lines.wait();
        CHECK(lines.count()==2 && lines.at(1).end==d.size());
    }
    d.replace(pos,bytes(L"中cd").size(),L"");
    Search cut(d,{L"AB后",true});
    cut.wait();
    CHECK(cut.count()==1);
}
void chunks() {
    std::string start((1<<18)-3,'x');
    Sample f(start+"aBc"+encode(L"北京",Encoding::utf8)+"0123\r\n"+std::string(13000,'a'));
    Document d(f.path);
    Search s(d,{L"abc北京01"});
    s.wait();
    CHECK(s.count()==1 && s.at(0).begin==start.size());
    Search digits(d,{LR"(abc北京\d+$)",false,true});
    digits.wait();
    CHECK(digits.count()==1 && digits.at(0).end==start.size()+13);
    Search all(d,{L"a"});
    all.wait();
    CHECK(all.count()==13001);
    for (Offset i:{13000,4096,1,4095,8192,8191}) CHECK(all.at(i).begin==d.size()-13001+i);
    Sample g(std::string("\x81\x41" "A"));
    Document gb(g.path,Format{Encoding::gbk});
    Search trail(gb,{L"A",true});
    trail.wait();
    CHECK(trail.count()==1 && trail.at(0).begin==2);
    Sample accents(encode(L"øÿŸ",Encoding::utf8));
    Document accented(accents.path);
    Search cases(accented,{L"Ÿ"});
    cases.wait();
    CHECK(cases.count()==2 && cases.at(0).begin==2);
    for (auto enc:{Encoding::utf8,Encoding::gbk,Encoding::gb18030,Encoding::utf16le}) {
        auto glyph=enc==Encoding::gbk ? L"测" : L"\U0001f600";
        auto prefix=encode(std::wstring(enc==Encoding::utf16le?131071:262143,L'x'),enc);
        Sample mixed(prefix+encode(glyph,enc)+encode(L"AB",enc));
        Document split(mixed.path,Format{enc});
        Search matches(split,{std::wstring(glyph)+L"aB"});
        Search pattern(split,{LR"(.ab$)",false,true});
        matches.wait();
        pattern.wait();
        CHECK(matches.count()==1 && pattern.count()==1);
        CHECK(matches.at(0).begin==prefix.size() && matches.at(0).end==split.size());
        CHECK(matches.at(0)==pattern.at(0));
    }
    Sample empty("");
    Document e(empty.path);
    Search none(e,{L"z"});
    none.wait();
    CHECK(none.count()==0);
    std::puts("Piece boundaries, streaming blocks, four encodings, regex, hit paging passed");
}
double seconds(Clock::time_point t) {
    return std::chrono::duration<double>(Clock::now()-t).count();
}
void bench(const wchar_t* path) {
    Document d(path);
    CHECK(d.size()==2ull<<30);
    d.wait();
    auto lines=d.indexedLines();
    auto start=Clock::now();
    Search dense(d,{L"sample",true});
    dense.wait();
    auto time=seconds(start);
    auto rate=d.size()/time/1e6;
    CHECK(dense.count()==lines-3);
    for (auto i:{Offset(0),dense.count()/2,dense.count()-1}) {
        auto m=dense.at(i);
        CHECK(d.table().read(m.begin,m.end-m.begin)=="sample");
    }
    std::printf("CP%u full scan %llu hits, %.3f s, %.1f MB/s\n",
                unsigned(d.format().encoding),(unsigned long long)dense.count(),time,rate);
    start=Clock::now();
    Search cn(d,{L"杭州,\"测试, SaMpLe"});
    cn.wait();
    auto cnTime=seconds(start);
    CHECK(cn.count()>5000000 && cn.count()<6000000);
    std::printf("mixed insensitive %llu hits, %.3f s, %.1f MB/s\n",
                (unsigned long long)cn.count(),cnTime,d.size()/cnTime/1e6);
    double worst=0;
    for (bool regex:{false,true}) {
        Search partial(d,{regex?LR"(\d+,[a-z])":L"sample",false,regex});
        while (partial.scanned()<2*1024*1024 && !partial.done()) Sleep(1);
        start=Clock::now();
        partial.cancel();
        partial.wait();
        double ms=seconds(start)*1000;
        CHECK(partial.scanned()>0 && partial.scanned()<d.size());
        std::printf("cancel %s %.3f ms at byte %llu\n",regex?"regex":"literal",ms,
                    (unsigned long long)partial.scanned());
        worst=std::max(worst,ms);
    }
    PROCESS_MEMORY_COUNTERS m{};
    CHECK(GetProcessMemoryInfo(GetCurrentProcess(),&m,sizeof m));
    std::printf("peak WS %zu bytes\n",m.PeakWorkingSetSize);
    CHECK(m.PeakWorkingSetSize<60000000);
    CHECK(worst<100);
    CHECK(rate>500);
    CHECK(d.size()/cnTime/1e6>500);
}
}
int wmain(int argc,wchar_t** argv) {
    try {
        if (argc>1) bench(argv[1]);
        else {
            csv();
            for (auto e:{Encoding::utf8,Encoding::gbk,Encoding::gb18030,Encoding::utf16le}) cross(e);
            chunks();
        }
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"FAIL: %s\n",e.what());
        return 1;
    }
}
