#include "core/document.hpp"
#include <psapi.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <random>

using namespace gp;
namespace {
using Clock = std::chrono::steady_clock;
double ms(Clock::time_point t) {
    return std::chrono::duration<double,std::milli>(Clock::now()-t).count();
}
void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}
PROCESS_MEMORY_COUNTERS memory() {
    PROCESS_MEMORY_COUNTERS m{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(),&m,sizeof m)) winError("GetProcessMemoryInfo");
    return m;
}
struct Stats {
    std::vector<double> times;
    template<class F> void measure(F fn) {
        auto start = Clock::now();
        fn();
        times.push_back(ms(start));
    }
    double report(const char* name) {
        std::sort(times.begin(),times.end());
        std::printf("%s n=%zu median=%.4f p99=%.4f max=%.4f ms\n",
                    name,times.size(),times[times.size()/2],times[times.size()*99/100],times.back());
        return times.back();
    }
};
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 2 || !*argv[1]) {
        std::fprintf(stderr,"Usage: bench_large_file.exe <2 GiB generator CSV>\n");
        return 2;
    }
    try {
        auto start = Clock::now();
        Document d(argv[1]);
        auto screen = d.viewport(0,60);
        double open = ms(start);
        const auto size = d.size();
        check(size == (2ull<<30),"expected exactly 2 GiB");
        check(screen.size() == 60 && screen[0] == L"id,城市,comment,price" &&
              screen[1].find(L"广州,\"测试, sample \"\"0\"\"") != std::wstring::npos,
              "first screen mismatch");
        check(d.lineStart(200).has_value(),"initial index");
        auto enc = d.format().encoding;
        check(enc == Encoding::utf8 || enc == Encoding::gbk,"unexpected encoding");
        std::printf("bytes=%llu encoding=%u first_60_lines=%.3f ms WS=%zu bytes\n",
                    (unsigned long long)size,unsigned(enc),open,memory().WorkingSetSize);
        std::fflush(stdout);
        std::mt19937_64 rng(7819);
        size_t live = 0;
        while (d.indexed() < size) {
            // Probe already indexed rows while the worker is still mapping new pages.
            Offset at = rng()%d.indexed();
            auto line = d.lineOf(at);
            check(line && !d.viewport(*line,60).empty(),"live scroll");
            ++live;
            Sleep(1);
        }
        d.wait();
        auto last = d.lineOf(size);
        check(last && *last > 1000000 && d.lineStart(*last) == size,"line count");
        std::printf("index=%.2f ms LF=%llu concurrent_scrolls=%zu\n",
                    ms(start),(unsigned long long)*last,live);
        auto scrollStart = Clock::now();
        size_t chars = 0;
        for (int i = 0; i < 2000; ++i) {
            auto line = i == 0 ? 0 : i == 1 ? *last-60 : rng()%(*last-60);
            auto rows = d.viewport(line,60);
            check(rows.size() == 60,"viewport size");
            for (auto& row : rows) {
                check(!row.empty() && row.find(L',') != row.npos,"bad row");
                chars += row.size();
            }
        }
        std::printf("2000 random screens=%.1f ms decoded=%zu UTF-16 units\n",ms(scrollStart),chars);
        std::array<Stats,5> stats;
        for (auto& st : stats) st.times.reserve(4096);
        auto marker = encode(L"中",enc);
        for (int i = 0; i < 2048; ++i) {
            Offset line = i%4 == 0 ? 0 : i%4 == 1 ? *last/2 : i%4 == 2 ? *last : rng()%*last;
            auto where = d.lineStart(line);
            check(where.has_value(),"line lookup");
            Offset p = *where;
            stats[0].measure([&]{ d.replace(p,0,L"中"); });
            check(d.table().read(p,marker.size()) == marker,"insert");
            stats[1].measure([&]{ d.replace(p,marker.size(),L"X"); });
            stats[2].measure([&]{ d.replace(p,1,L""); });
            for (int k=0;k<3;++k) stats[3].measure([&]{ check(d.undo(),"undo"); });
            for (int k=0;k<3;++k) stats[4].measure([&]{ check(d.redo(),"redo"); });
            check(d.size() == size && d.lineStart(line) == p,"edit restoration");
        }
        double worst = 0;
        const char* names[] = {"insert","replace","delete","undo","redo"};
        for (int i=0;i<5;++i) worst = std::max(worst,stats[i].report(names[i]));
        auto m = memory();
        std::printf("WS=%zu peak_WS=%zu bytes (%.2f MiB)\n",m.WorkingSetSize,
                    m.PeakWorkingSetSize,m.PeakWorkingSetSize/1048576.0);
        check(open < 50.0,"first screen >= 50 ms");
        check(m.PeakWorkingSetSize < 60000000,"peak WS >= 60 MB");
        check(worst < 1.0,"edit/undo/redo >= 1 ms");
        std::puts("BENCH PASSED");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"FAIL: %s\n",e.what());
        return 1;
    }
}
