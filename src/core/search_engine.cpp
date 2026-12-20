#include "search_engine.hpp"
#include "basic_regex.hpp"
#include <algorithm>
#include <bit>
#include <cstring>
#include <emmintrin.h>

namespace gp {
namespace {
constexpr size_t chunk=256*1024, batch=4096;
size_t step(const unsigned char* p,Encoding enc) {
    if (enc==Encoding::utf16le) return p[1]>=0xd8 && p[1]<=0xdb ? 4 : 2;
    if (*p<128) return 1;
    if (enc==Encoding::utf8) return *p<0xe0?2:*p<0xf0?3:4;
    if (enc==Encoding::gbk) return *p==0x80?1:2;
    return p[1]>='0' && p[1]<='9'?4:2;
}

// Choose a character boundary near the nominal block size. GBK trail bytes
// can themselves resemble lead bytes; only a delimiter is a safe restart.
size_t boundary(std::string_view s,size_t n,Encoding enc) {
    if (n==s.size()) return n;
    auto p=reinterpret_cast<const unsigned char*>(s.data());
    if (enc==Encoding::utf8) {
        while (n && (p[n]&0xc0)==0x80) --n;
    } else if (enc==Encoding::utf16le) {
        if (p[n+1]>=0xdc && p[n+1]<=0xdf) n-=2;
    } else {
        for (size_t i=n;i>n-256;--i) if (p[i-1]<0x30) return i;
        size_t i=0;
        while (i<n) i+=step(p+i,enc);
        return i;
    }
    if (!n) throw std::invalid_argument("bad character boundary");
    return n;
}

struct Literal {
    std::string lo,hi;
    Encoding enc;
    bool exact, unicodeCase=false;
    std::wstring wide;

    Literal(const Query& q,Encoding e) : enc(e) {
        lo=hi=encode(q.text,e);
        if (!q.matchCase) {
            // Map characters before encoding so GBK trail bytes never get
            // mistaken for ASCII letters when constructing the needle.
            auto mapped=[&](DWORD flags) {
                std::wstring w(q.text.size(),0);
                if (!LCMapStringW(LOCALE_INVARIANT,flags,q.text.data(),int(w.size()),
                                  w.data(),int(w.size()))) return lo;
                try { return encode(w,e); } catch (const std::invalid_argument&) { return lo; }
            };
            auto lower=mapped(LCMAP_LOWERCASE), upper=mapped(LCMAP_UPPERCASE);
            if (lower.size()==lo.size() && upper.size()==lo.size()) {
                lo=std::move(lower);
                hi=std::move(upper);
                for (size_t i=0;i<lo.size();++i) {
                    if (lo[i]!=hi[i] && (static_cast<unsigned char>(lo[i])>=128 ||
                        static_cast<unsigned char>(hi[i])>=128)) {
                        unicodeCase=true;
                        wide=q.text;
                        break;
                    }
                }
            }
        }
        exact=lo==hi;
    }

    bool matches(const char* p) const {
        if (exact) return !std::memcmp(p,lo.data(),lo.size());
        for (size_t i=0;i<lo.size();++i)
            if (p[i]!=lo[i] && p[i]!=hi[i]) return false;
        // Two different multibyte characters can share a mixture of case
        // variant bytes. Only accept a complete character-wise comparison.
        if (unicodeCase) {
            try {
                auto text=decode({p,lo.size()},enc);
                return CompareStringOrdinal(text.data(),int(text.size()),wide.data(),int(wide.size()),TRUE)==CSTR_EQUAL;
            } catch (const std::invalid_argument&) { return false; }
        }
        return true;
    }

    template<class Report>
    void find(std::string_view s,size_t starts,Offset base,Offset& skip,
              const std::stop_token& stop,Report report) const {
        const auto m=lo.size();
        if (s.size()<m) return;
        starts=std::min(starts,s.size()-m+1);
        size_t known=0;
        const char* p=s.data();
        auto bytes=reinterpret_cast<const unsigned char*>(p);
        auto check=[&](size_t i) {
            if (base+i<skip || (enc==Encoding::utf16le && i%2) || !matches(p+i)) return;
            if (enc==Encoding::gbk || enc==Encoding::gb18030) {
                if (i>known && bytes[i-1]>=0x81) {
                    if (enc==Encoding::gbk) {
                        size_t j=i;
                        while (j>known && bytes[j-1]>=0x81 && bytes[j-1]<=0xfe) --j;
                        if ((i-j)%2) { known=i+1; return; }
                    } else {
                        while (known<i) known+=step(bytes+known,enc);
                        if (known!=i) return;
                    }
                } else if (enc==Encoding::gb18030 && i>known && bytes[i-1]>='0' && bytes[i-1]<='9') {
                    while (known<i) known+=step(bytes+known,enc);
                    if (known!=i) return;
                }
                if (i<known) return;
                known=i+m;
            }
            skip=base+i+m;
            report(Match{base+i,skip});
        };
        // Filter sixteen candidate starts at a time, then verify whole matches.
        auto mask=[&](size_t i,size_t j) {
            auto v=_mm_loadu_si128(reinterpret_cast<const __m128i*>(p+i+j));
            auto same=_mm_cmpeq_epi8(v,_mm_set1_epi8(lo[j]));
            if (lo[j]!=hi[j]) same=_mm_or_si128(same,_mm_cmpeq_epi8(v,_mm_set1_epi8(hi[j])));
            return same;
        };
        size_t i=0;
        for (;i+16<=starts;i+=16) {
            if (!(i%1024) && stop.stop_requested()) return;
            auto a=mask(i,0);
            if (m>1) a=_mm_and_si128(a,mask(i,m-1));
            unsigned bits=_mm_movemask_epi8(a);
            while (bits) {
                check(i+std::countr_zero(bits));
                bits&=bits-1;
            }
        }
        for (;i<starts;++i) check(i);
    }
};
}

// Full pages spill as delta-coded offsets to a private delete-on-close file.
// The UI retains direct ordinal access without allocating an array per hit.
struct Search::Results {
    std::mutex mutex;
    HANDLE file=INVALID_HANDLE_VALUE;
    std::vector<Offset> offsets{0};
    std::vector<Match> tail,cache;
    Offset cached=UINT64_MAX;
    ~Results() { if (file!=INVALID_HANDLE_VALUE) CloseHandle(file); }

    void seek(Offset off) {
        LARGE_INTEGER p{};
        p.QuadPart=off;
        if (!SetFilePointerEx(file,p,nullptr,FILE_BEGIN)) winError("seek hits");
    }
    void spill() {
        if (file==INVALID_HANDLE_VALUE) {
            wchar_t dir[MAX_PATH+1]{};
            auto n=GetTempPathW(MAX_PATH,dir);
            if (!n || n>=MAX_PATH) winError("hit cache path");
            // GetTempFileNameW creates a closed file before reopening it,
            // leaving a leak window on process death. Create the single
            // non-inheritable, delete-on-close handle in one operation.
            static std::atomic<Offset> serial{0};
            for (int i=0;i<128;++i) {
                auto path=std::wstring(dir)+L"gigapad-hits-"+std::to_wstring(GetCurrentProcessId())
                         +L"-"+std::to_wstring(++serial)+L".tmp";
                file=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE|DELETE,
                    FILE_SHARE_DELETE,nullptr,CREATE_NEW,
                    FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
                if (file!=INVALID_HANDLE_VALUE) break;
                if (GetLastError()!=ERROR_FILE_EXISTS) winError("create hit cache");
            }
            if (file==INVALID_HANDLE_VALUE) winError("hit cache collision",ERROR_FILE_EXISTS);
        }
        std::vector<unsigned char> data;
        data.reserve(2*batch+32);
        auto put=[&](Offset x) {
            while (x>=128) { data.push_back((x&127)|128); x>>=7; }
            data.push_back(static_cast<unsigned char>(x));
        };
        Offset prev=0;
        for (auto hit:tail) {
            put(hit.begin-prev);
            put(hit.end-hit.begin);
            prev=hit.end;
        }
        seek(offsets.back());
        DWORD written=0;
        if (!WriteFile(file,data.data(),DWORD(data.size()),&written,nullptr) || written!=data.size())
            winError("write hit cache");
        offsets.push_back(offsets.back()+written);
        tail.clear();
    }
    void publish(const std::vector<Match>& hits) {
        std::lock_guard lock(mutex);
        for (auto h:hits) {
            if (tail.size()==batch) spill();
            tail.push_back(h);
        }
    }
    Match get(Offset i) {
        std::lock_guard lock(mutex);
        auto page=i/batch;
        if (page==offsets.size()-1) return tail.at(i%batch);
        if (page!=cached) {
            seek(offsets.at(page));
            std::vector<unsigned char> data(offsets.at(page+1)-offsets[page]);
            DWORD got=0;
            if (!ReadFile(file,data.data(),DWORD(data.size()),&got,nullptr) || got!=data.size())
                winError("read hit cache");
            size_t pos=0;
            auto get=[&] {
                Offset x=0;
                for (unsigned shift=0;shift<64;shift+=7) {
                    auto b=data.at(pos++);
                    x|=Offset(b&127)<<shift;
                    if (b<128) return x;
                }
                throw std::runtime_error("invalid hit cache");
            };
            cache.clear();
            Offset prev=0;
            for (size_t j=0;j<batch;++j) {
                auto start=prev+get();
                prev=start+get();
                cache.push_back({start,prev});
            }
            cached=page;
        }
        return cache.at(i%batch);
    }
};

Search::Search(const Document& doc,Query q) : owner_(&doc),results_(std::make_unique<Results>()) {
    worker_=std::jthread([this,&doc,q=std::move(q)](std::stop_token token) {
        try { scan(doc,q,token); }
        catch (...) { error_=std::current_exception(); failed_=true; }
        done_=true;
    });
    doc.readers_.push_back(this);
}
Search::~Search() {
    cancel();
    join();
    if (owner_) std::erase(owner_->readers_,this);
}
void Search::join() {
    if (worker_.joinable()) worker_.join();
}
void Search::wait() {
    join();
    if (error_) std::rethrow_exception(error_);
}
Match Search::at(Offset i) const {
    if (i>=count()) throw std::out_of_range("match index");
    return results_->get(i);
}

void Search::scan(const Document& doc,const Query& query,std::stop_token stop) {
    if (query.text.empty() || query.text.size()>4096) throw std::invalid_argument("query length");
    const auto fmt=doc.format();
    auto& table=doc.table();
    auto view=table.stream();
    std::vector<Match> pending;
    pending.reserve(batch);
    auto publish=[&] {
        if (pending.empty()) return;
        results_->publish(pending);
        count_.fetch_add(pending.size());
        pending.clear();
    };
    auto report=[&](Match hit) {
        matchedBytes_+=hit.end-hit.begin;
        pending.push_back(hit);
        if (pending.size()==batch) publish();
    };
    std::optional<BasicRegex> regex;
    std::optional<Literal> literal;
    if (query.regex) regex.emplace(query,report);
    else literal.emplace(query,fmt.encoding);
    Offset pos=fmt.bom, skip=pos;
    std::string data;
    const size_t extra=literal?literal->lo.size()+4:4;
    while (pos<table.size() && !stop.stop_requested()) {
        table.readInto(pos,std::min<Offset>(chunk+extra,table.size()-pos),data,view);
        size_t n=data.size()<=chunk+3 ? data.size() : boundary(data,chunk,fmt.encoding);
        if (literal) literal->find(data,n,pos,skip,stop,report);
        else {
            auto w=decode(std::string_view(data).substr(0,n),fmt.encoding);
            auto bytes=reinterpret_cast<const unsigned char*>(data.data());
            size_t b=0;
            for (size_t i=0;i<w.size();++i) {
                if (!(i%256) && stop.stop_requested()) return;
                char32_t c=w[i];
                if (c>=0xd800 && c<=0xdbff) {
                    if (++i==w.size()) throw std::invalid_argument("regex surrogate");
                    c=0x10000+((c-0xd800)<<10)+(w[i]-0xdc00);
                }
                if (b>=n) throw std::invalid_argument("regex byte offset");
                auto next=b+step(bytes+b,fmt.encoding);
                regex->step(c,pos+b);
                b=next;
            }
        }
        if (stop.stop_requested()) return;
        publish();
        pos+=n;
        scanned_=pos;
    }
    if (!stop.stop_requested()) {
        if (regex) regex->finish(pos);
        publish();
        scanned_=table.size();
    }
}
}
