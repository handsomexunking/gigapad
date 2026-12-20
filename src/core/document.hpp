#pragma once
#include "encoding.hpp"
#include "piece_table.hpp"

namespace gp {
class Search;
enum class Eol { keep, crlf, lf };
struct Output {
    std::wstring path;
    std::optional<Format> convert;
    Search* hits=nullptr;
    std::wstring replacement;
    bool acceptLoss=false;
    Eol eol=Eol::keep;
    bool exportLines=false,header=false,protectSource=false;
};
struct WriteState {
    std::atomic<unsigned> percent{0};
    std::atomic<bool> cancel{false};
    Offset losses=0,lines=0,bytes=0;
};
struct SpaceError : std::runtime_error {
    Offset need,available;
    SpaceError(Offset n,Offset a):std::runtime_error("insufficient space"),need(n),available(a){}
};
struct LossWarning : std::runtime_error {
    LossWarning():std::runtime_error("lossy conversion requires confirmation"){}
};
std::wstring absolutePath(const std::wstring& path);
class Document {
    friend class Search;
    // Only the document owner registers or retires readers. Search workers
    // never manipulate this list or call mutating Document methods.
    mutable std::vector<Search*> readers_;
    void stopReaders();
    std::wstring path_;
    MappedFile file_;
    BY_HANDLE_FILE_INFORMATION baseline_{};
    MappedFile::Window view_{file_};
    Format format_{};
    std::unique_ptr<PieceTable> table_;
    std::unique_ptr<LineIndex> index_;
    void attach(bool reset);
    void detach();
public:
    void checkBoundary(Offset pos) const;
    explicit Document(const std::wstring& path, std::optional<Format> forced = {});
    ~Document();
    const std::wstring& path() const { return path_; }
    bool changed() const;
    bool isSource(const std::wstring& path) const;
    bool readOnly() const { return !path_.empty() && (file_.info().dwFileAttributes & FILE_ATTRIBUTE_READONLY); }
    void reinterpretAs(Format fmt,Offset line);
    // Return false only on cancellation before commit. cap is a testable
    // upper bound on the real volume's reported free space.
    bool write(const Output&, WriteState&, Offset cap=UINT64_MAX);
    Format format() const { return format_; }
    const PieceTable& table() const {
        if (!index_) throw std::logic_error("document detached");
        return *table_;
    }
    Offset size() const { return table().size(); }
    Offset originalSize() const { return file_.size(); }
    Offset indexed() const { return index_ ? index_->progress() : 0; }
    void wait() { table(); index_->wait(); }
    Offset indexedLines() const { return table().indexedBreaks(*index_) + 1; }
    std::optional<Offset> lineStart(Offset n) const { return table().lineStart(n,*index_); }
    std::optional<Offset> lineOf(Offset p) const { return table().lineOf(p,*index_); }
    std::vector<std::wstring> viewport(Offset line, size_t rows, size_t cap = 16384) const;
    void replace(Offset pos, Offset erased, std::wstring_view text);
    void replaceMany(const std::vector<Splice>& changes);
    bool undo() { table(); stopReaders(); return table_->undo(); }
    bool redo() { table(); stopReaders(); return table_->redo(); }
    void save();
};
}
