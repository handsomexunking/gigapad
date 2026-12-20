#include "document.hpp"
#include "search_engine.hpp"
#include <algorithm>
#include <atomic>
#include <utility>
#include <cstring>

namespace gp {
std::wstring absolutePath(const std::wstring& path) {
    if (path.empty()) return {};
    auto n = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (!n) winError("GetFullPathNameW");
    std::wstring full(n, 0);
    auto size = GetFullPathNameW(path.c_str(), n, full.data(), nullptr);
    if (!size || size >= n) winError("GetFullPathNameW");
    full.resize(size);
    if (full.size()>=230 && !full.starts_with(L"\\\\?\\")) {
        if (full.starts_with(L"\\\\")) return L"\\\\?\\UNC\\"+full.substr(2);
        return L"\\\\?\\"+full;
    }
    return full;
}
namespace {

class TempFile {
    HANDLE handle_ = INVALID_HANDLE_VALUE;
public:
    std::wstring path;
    bool keep = false;
    explicit TempFile(const std::wstring& target) {
        static std::atomic<unsigned> seq{0};
        for (int i = 0; i < 100; ++i) {
            path = target.substr(0, target.find_last_of(L"\\/")+1) + L".gp-tmp-" +
                   std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++seq);
            handle_ = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                                  CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle_ != INVALID_HANDLE_VALUE) return;
            if (GetLastError() != ERROR_FILE_EXISTS) winError("create temporary file");
        }
        winError("temporary file collision", ERROR_FILE_EXISTS);
    }
    ~TempFile() {
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
        if (!keep) DeleteFileW(path.c_str());
    }
    void write(std::string_view chunk) {
        while (!chunk.empty()) {
            DWORD written = 0;
            if (!WriteFile(handle_, chunk.data(), DWORD(chunk.size()), &written, nullptr))
                winError("write temporary file");
            if (!written) winError("short write", ERROR_WRITE_FAULT);
            chunk.remove_prefix(written);
        }
    }
    void finish() {
        if (!FlushFileBuffers(handle_)) winError("flush temporary file");
        if (!CloseHandle(std::exchange(handle_, INVALID_HANDLE_VALUE))) winError("close temporary file");
    }
};

bool sameFile(const BY_HANDLE_FILE_INFORMATION& a, const BY_HANDLE_FILE_INFORMATION& b) {
    return a.dwVolumeSerialNumber == b.dwVolumeSerialNumber &&
           a.nFileIndexHigh == b.nFileIndexHigh && a.nFileIndexLow == b.nFileIndexLow &&
           a.nFileSizeHigh == b.nFileSizeHigh && a.nFileSizeLow == b.nFileSizeLow &&
           !CompareFileTime(&a.ftLastWriteTime, &b.ftLastWriteTime);
}
}

Document::Document(const std::wstring& path, std::optional<Format> forced)
    : path_(absolutePath(path)) {
    if (!path_.empty()) {
        file_.open(path_.c_str());
        baseline_=file_.info();
    }
    format_ = forced ? *forced : detect(view_.at(0).substr(0, 65536));
    if (forced && format_.bom) {
        auto start=view_.at(0);
        if (!(format_.encoding==Encoding::utf8 && start.starts_with("\xef\xbb\xbf")) &&
            !(format_.encoding==Encoding::utf16le && start.starts_with("\xff\xfe")))
            format_.bom=0;
    }
    if (format_.bom > file_.size() || format_.bom % format_.unit())
        throw std::invalid_argument("invalid BOM size");
    attach(true);
}

Document::~Document() { stopReaders(); }

void Document::stopReaders() {
    for (auto reader:readers_) reader->cancel();
    for (auto reader:readers_) {
        reader->join();
        reader->owner_=nullptr;
    }
    readers_.clear();
}

void Document::attach(bool reset) {
    if (reset) table_ = std::make_unique<PieceTable>(view_, file_.size(), format_.unit());
    index_ = std::make_unique<LineIndex>(file_, view_, format_.unit());
}

void Document::detach() {
    index_.reset(); // jthread requests stop and joins before either handle closes
    view_.reset();
    file_.close();
}

void Document::checkBoundary(Offset pos) const {
    if (pos < format_.bom || pos > size() || pos%format_.unit())
        throw std::invalid_argument("invalid text offset");
    if (pos == format_.bom || pos == size()) return;
    if (format_.encoding == Encoding::utf16le) {
        if (size()-pos < 2) throw std::invalid_argument("partial UTF-16");
        auto hi = static_cast<unsigned char>(table().read(pos+1,1)[0]);
        if (hi >= 0xdc && hi <= 0xdf) throw std::invalid_argument("split surrogate");
    } else if (format_.encoding == Encoding::utf8) {
        if ((table().read(pos,1)[0] & 0xc0) == 0x80) throw std::invalid_argument("split UTF-8");
    } else {
        // In GBK a trailing run of lead-range bytes must contain whole pairs.
        // For GB18030 first find a delimiter that cannot be part of a sequence.
        auto p = pos;
        while (p > format_.bom) {
            auto count = std::min<Offset>(4096, p-format_.bom);
            auto s = table().read(p-count, count);
            while (count) {
                auto b = static_cast<unsigned char>(s[count-1]);
                if (format_.encoding == Encoding::gbk) {
                    if (b < 0x81 || b > 0xfe) break;
                } else if (b < 0x30 || (b > 0x39 && b < 0x40) || b == 0x7f) break;
                --count;
                --p;
            }
            if (count) break;
        }
        if (format_.encoding == Encoding::gbk) {
            if ((pos-p)%2) throw std::invalid_argument("split GBK");
            return;
        }
        while (p < pos) {
            auto chunk = table().read(p,std::min<Offset>(65536,pos-p));
            auto n = completePrefix(chunk, format_.encoding);
            if (!n) throw std::invalid_argument("split GB18030");
            p += n;
        }
    }
}

void Document::replace(Offset pos, Offset erased, std::wstring_view text) {
    if (pos > size() || erased > size()-pos) throw std::out_of_range("replace");
    checkBoundary(pos);
    if (erased) checkBoundary(pos+erased);
    auto encoded=encode(text,format_.encoding);
    stopReaders();
    table_->replace(pos, erased, encoded);
}

void Document::replaceMany(const std::vector<Splice>& changes) {
    for (auto& c:changes) {
        checkBoundary(c.begin);
        checkBoundary(c.end);
        decode(c.bytes,format_.encoding);
    }
    stopReaders();
    table_->replaceMany(changes);
}

std::vector<std::wstring> Document::viewport(Offset line, size_t rows, size_t cap) const {
    std::vector<std::wstring> result;
    auto start = lineStart(line);
    if (!start || !rows) return result;
    const unsigned unit = format_.unit();
    if (cap < unit || cap > 1024*1024) throw std::invalid_argument("viewport byte limit");
    cap -= cap%unit;
    Offset pos = line ? *start : format_.bom;
    std::string buffer;
    Offset origin = pos;
    while (result.size() < rows) {
        if (pos < origin || pos-origin >= buffer.size() ||
            (buffer.size()-(pos-origin) < cap && origin+buffer.size() < size())) {
            origin = pos;
            buffer = table().read(pos, std::min<Offset>(size()-pos, std::max<size_t>(cap, 65536)));
        }
        auto s = std::string_view(buffer).substr(pos-origin,cap);
        size_t end = 0;
        while (end < s.size() && !(s[end] == '\n' && (unit == 1 ||
               (end+1 < s.size() && !s[end+1])))) end += unit;
        if (end > s.size()) throw std::invalid_argument("odd UTF-16 length");
        bool lf = end < s.size();
        bool clipped = !lf && end < size()-pos;
        auto text = decode(s.substr(0,end), format_.encoding, clipped);
        if (lf && !text.empty() && text.back() == L'\r') text.pop_back();
        result.push_back(std::move(text));
        if (result.size() == rows) break;
        if (lf) pos += end+unit;
        else if (clipped) {
            auto next = lineStart(line + result.size());
            if (!next) break;
            pos = *next;
        } else break;
    }
    return result;
}

void Document::reinterpretAs(Format fmt,Offset line) {
    if (fmt.unit()!=format_.unit() || table().modified() || changed())
        throw std::logic_error("reopen required");
    stopReaders();
    if (fmt.bom && !view_.at(0).starts_with(encode(L"\ufeff",fmt.encoding))) fmt.bom=0;
    auto old=format_;
    format_=fmt;
    try {
        viewport(0,1);
        viewport(line,60);
        // Same LF unit, so the byte checkpoints remain valid. Discard
        // dormant redo entries that were encoded for the previous format.
        table_=std::make_unique<PieceTable>(view_,file_.size(),fmt.unit());
    } catch (...) { format_=old; throw; }
}

bool Document::isSource(const std::wstring& path) const {
    if (path_.empty()) return false;
    auto full=absolutePath(path);
    if (!_wcsicmp(full.c_str(),path_.c_str())) return true;
    // Reject aliases including hard links, short names and symlinks.
    auto h=CreateFileW(full.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|
                       FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    if (h==INVALID_HANDLE_VALUE) {
        if (GetLastError()!=ERROR_FILE_NOT_FOUND && GetLastError()!=ERROR_PATH_NOT_FOUND)
            winError("check destination identity");
        return false;
    }
    BY_HANDLE_FILE_INFORMATION i{};
    bool ok=GetFileInformationByHandle(h,&i);
    CloseHandle(h);
    if (!ok) throw std::runtime_error("cannot check destination identity");
    return baseline_.dwVolumeSerialNumber==i.dwVolumeSerialNumber &&
           baseline_.nFileIndexHigh==i.nFileIndexHigh && baseline_.nFileIndexLow==i.nFileIndexLow;
}

bool Document::changed() const {
    if (path_.empty()) return false;
    HANDLE h=CreateFileW(path_.c_str(),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    if (h==INVALID_HANDLE_VALUE) return true;
    BY_HANDLE_FILE_INFORMATION current{};
    bool match=GetFileInformationByHandle(h,&current) && sameFile(baseline_,current);
    CloseHandle(h);
    return !match;
}

namespace {
void checkSpace(const std::wstring& target,Offset bytes,Offset limit) {
    auto dir=target.substr(0,target.find_last_of(L"\\/")+1);
    ULARGE_INTEGER free{};
    if (!GetDiskFreeSpaceExW(dir.c_str(),&free,nullptr,nullptr)) winError("GetDiskFreeSpaceExW");
    Offset margin=std::clamp<Offset>(bytes/50+(bytes%50!=0),16ull<<20,64ull<<20);
    Offset available=std::min<Offset>(free.QuadPart,limit);
    if (bytes>UINT64_MAX-margin || available<bytes+margin)
        throw SpaceError(bytes>UINT64_MAX-margin?UINT64_MAX:bytes+margin,available);
}

// Fast path for representable chunks. Bisect failures down to one scalar,
// never counting the two halves of a supplementary character separately.
void convertChunk(std::wstring_view w,Encoding target,std::string& out,Offset& losses) {
    try { out+=encode(w,target); return; }
    catch (const std::invalid_argument&) { if (target!=Encoding::gbk) throw; }
    size_t i=w.size()/2;
    if (i && w[i]>=0xdc00 && w[i]<=0xdfff) --i;
    if (!i) { out+='?'; ++losses; return; }
    convertChunk(w.substr(0,i),target,out,losses);
    convertChunk(w.substr(i),target,out,losses);
}

struct Cancelled {};

// The sizing and writing passes use identical byte intervals. No full line
// needs to fit in a buffer, even when a hit lies at the end of a huge row.
Offset streamLines(const Document& doc,const Output& plan,WriteState& state,TempFile* dest) {
    const auto fmt=doc.format();
    const Offset unit=fmt.unit(),size=doc.size(),chunk=256*1024;
    const bool exporting=plan.exportLines;
    const Offset count=exporting?plan.hits->count():0;
    Offset index=0,total=0,lines=0,base=0,line=fmt.bom;
    Match hit=count?plan.hits->at(0):Match{};
    std::string in,out;
    auto flush=[&] {
        if (state.cancel) throw Cancelled{};
        if (dest && !out.empty()) dest->write(out);
        out.clear();
    };
    auto charge=[&](Offset length) {
        if (length>UINT64_MAX-total) throw std::length_error("output size");
        total+=length;
    };
    auto copy=[&](Offset from,Offset end) {
        charge(end-from);
        if (!dest) return;
        // Reread only earlier blocks of a line that straddles a window.
        while (from<end && from<base) {
            auto n=std::min({chunk,end-from,base-from});
            out+=doc.table().read(from,n);
            from+=n;
            if (out.size()>=chunk) flush();
        }
        if (from<end) out.append(in,from-base,end-from);
        if (out.size()>=chunk) flush();
    };
    auto finish=[&](Offset end,bool lf,bool cr) {
        if (exporting) {
            // A spanning match intersects every physical line it touches.
            bool selected=(line==fmt.bom && plan.header) || (index<count && hit.begin<end);
            if (selected) { copy(line,end); ++lines; }
            while (index<count && hit.end<=end) {
                if (!(index%4096) && state.cancel) throw Cancelled{};
                if (++index<count) hit=plan.hits->at(index);
            }
        } else if (!lf || cr==(plan.eol==Eol::crlf)) copy(line,end);
        else {
            copy(line,end-(cr?2:1)*unit);
            const bool wide=unit==2;
            if (!cr) {
                charge(unit);
                if (dest) out.append("\r\0",wide?2:1);
            }
            charge(unit);
            if (dest) out.append("\n\0",wide?2:1);
        }
        line=end;
    };
    if (fmt.bom) {
        charge(fmt.bom);
        if (dest) out=doc.table().read(0,fmt.bom);
    }
    bool trailingCR=false;
    for (base=fmt.bom;base<size;base+=in.size()) {
        if (state.cancel) throw Cancelled{};
        state.percent=(dest?40:0)+unsigned(double(base)/size*(dest?59:40));
        in=doc.table().read(base,std::min(chunk,size-base));
        if (in.size()%unit) throw std::invalid_argument("incomplete UTF-16 unit");
        size_t p=0;
        while (p<in.size()) {
            auto lf=static_cast<const char*>(std::memchr(in.data()+p,'\n',in.size()-p));
            if (!lf) break;
            auto i=size_t(lf-in.data());
            p=i+1;
            if (unit==2 && (i%2 || in[i+1])) continue;
            bool cr=i ? in[i-unit]=='\r' && (unit==1 || !in[i-1]) : trailingCR;
            finish(base+i+unit,true,cr);
            p=i+unit;
        }
        trailingCR=in[in.size()-unit]=='\r' && (unit==1 || !in.back());
        if (base+in.size()==size && line<size) finish(size,false,false);
    }
    flush();
    if (dest) { state.lines=lines; state.bytes=total; }
    return total;
}

}
void Document::save() {
    if (!table().modified()) return;
    WriteState state;
    write({},state);
}

bool Document::write(const Output& plan,WriteState& state,Offset cap) try {
    auto target=plan.path.empty()?path_:absolutePath(plan.path);
    if (target.empty()) throw std::invalid_argument("choose a file name");
    bool same=!_wcsicmp(target.c_str(),path_.c_str());
    const bool separate=plan.exportLines || plan.protectSource || readOnly();
    if (separate && isSource(target)) throw std::invalid_argument("choose a different output path");
    if (same && changed()) throw std::runtime_error("source changed; use Save As");
    const bool lines=plan.exportLines || plan.eol!=Eol::keep;
    if ((plan.exportLines && !plan.hits) || (lines && plan.convert) ||
        (plan.eol!=Eol::keep && plan.hits)) throw std::invalid_argument("invalid output plan");
    auto fmt=plan.convert.value_or(format_);
    auto hits=plan.hits;
    std::string replacement;
    Offset bytes=size();
    if (hits) {
        if (plan.convert || hits->owner_!=this || !hits->done())
            throw std::invalid_argument("stale or unfinished search");
        hits->wait();
        if (hits->scanned()!=size() || !hits->count()) throw std::invalid_argument("incomplete search");
    }
    if (hits && !plan.exportLines) {
        replacement=encode(plan.replacement,format_.encoding);
        bytes-=hits->matchedBytes_;
        if (replacement.size()>(UINT64_MAX-bytes)/hits->count()) throw std::length_error("output");
        bytes+=hits->count()*replacement.size();
    }
    if (!plan.exportLines) stopReaders();
    if (lines) bytes=streamLines(*this,plan,state,nullptr);
    auto progress=[&](Offset pos,unsigned base,unsigned span) {
        if (state.cancel) throw Cancelled{};
        state.percent=base+unsigned(double(pos)/std::max<Offset>(1,size())*span);
    };
    auto transcode=[&](TempFile* file) {
        Offset total=0,losses=0;
        auto emit=[&](std::string_view data) {
            if (data.size()>UINT64_MAX-total) throw std::length_error("output");
            if (file) file->write(data);
            total+=data.size();
        };
        if (fmt.bom) emit(encode(L"\ufeff",fmt.encoding));
        for (Offset p=format_.bom;p<size();) {
            progress(p,file?45:0,file?54:45);
            auto in=table().read(p,std::min<Offset>(size()-p,256*1024));
            size_t n=in.size();
            if (p+n<size()) {
                if (format_.unit()==1) n=completePrefix(in,format_.encoding);
                else if ((static_cast<unsigned char>(in[n-1])&0xfc)==0xd8) n-=2;
            }
            if (!n) throw std::invalid_argument("incomplete character");
            auto w=decode(std::string_view(in).substr(0,n),format_.encoding);
            std::string out;
            convertChunk(w,fmt.encoding,out,losses);
            emit(out);
            p+=n;
        }
        if (!file) state.losses=losses;
        else if (losses!=state.losses || total!=bytes) throw std::runtime_error("conversion changed");
        return total;
    };
    if (plan.convert) {
        if (fmt.bom && fmt.bom!=encode(L"\ufeff",fmt.encoding).size())
            throw std::invalid_argument("invalid BOM size");
        bytes=transcode(nullptr);
        if (state.losses && !plan.acceptLoss) throw LossWarning{};
    }
    checkSpace(target,bytes,cap);
    if (state.cancel) return false;
    TempFile tmp(target);
    if (lines) {
        if (streamLines(*this,plan,state,&tmp)!=bytes) throw std::runtime_error("output size mismatch");
    } else if (plan.convert) transcode(&tmp);
    else if (hits) {
        // Walk cached, ordered hit pages once. Bound memory independently
        // of both match count and distance between consecutive matches.
        Offset cursor=0,written=0,base=0;
        std::string in,out;
        auto flush=[&] {
            tmp.write(out);
            written+=out.size();
            out.clear();
            progress(cursor,0,99);
        };
        auto copyUntil=[&](Offset end) {
            if (end<cursor || end>size()) throw std::logic_error("invalid match");
            while (cursor<end) {
                if (cursor>=base+in.size()) {
                    base=cursor;
                    in=table().read(base,std::min<Offset>(size()-base,256*1024));
                }
                auto n=std::min(end-cursor,base+in.size()-cursor);
                out.append(in,cursor-base,n);
                cursor+=n;
                if (out.size()>=256*1024) flush();
            }
        };
        for (Offset i=0;i<hits->count();++i) {
            if (!(i%4096)) progress(cursor,0,99);
            auto m=hits->at(i);
            copyUntil(m.begin);
            cursor=m.end;
            out+=replacement;
            if (out.size()>=256*1024) flush();
        }
        copyUntil(size());
        flush();
        if (written!=bytes) throw std::runtime_error("output size mismatch");
    } else {
        for (Offset p=0;p<size();) {
            progress(p,0,99);
            auto data=table().read(p,std::min<Offset>(size()-p,1<<20));
            tmp.write(data);
            p+=data.size();
        }
    }
    tmp.finish();
    if (state.cancel) return false;
    if (same && changed()) throw std::runtime_error("source changed; use Save As");
    if (separate && isSource(target)) throw std::invalid_argument("choose a different output path");
    if (state.cancel) return false;
    // Save As keeps the old document attached until the new path commits.
    if (same) detach();
    if (!MoveFileExW(tmp.path.c_str(),target.c_str(),
                     MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
        DWORD error=GetLastError();
        if (same) {
            try {
                file_.open(path_.c_str());
                if (!sameFile(baseline_,file_.info())) throw std::runtime_error("source changed");
                attach(false);
            } catch (...) {
                tmp.keep=true;
                throw std::runtime_error("replace and reopen failed; recovery copy retained in .gp-tmp-*");
            }
        }
        winError("replace original",error);
    }
    tmp.keep=true;
    if (plan.exportLines) { state.percent=100; return true; }
    if (!same) detach();
    path_=std::move(target);
    format_=fmt;
    try {
        file_.open(path_.c_str());
        baseline_=file_.info();
        attach(true);
    } catch (...) { throw std::runtime_error("file committed but reopen failed"); }
    state.percent=100;
    return true;
} catch (const Cancelled&) { return false; }
}
