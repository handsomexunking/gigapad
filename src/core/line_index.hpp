#pragma once
#include "mapped_file.hpp"
#include <atomic>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace gp {
// rank(p) counts complete LF units before p. select(k) locates the byte
// just after LF number k. select(0) is byte zero.
class LineIndex {
    struct Anchor { Offset bytes, breaks; };
    const MappedFile& file_;
    MappedFile::Window& reader_;
    unsigned unit_;
    mutable std::mutex mutex_;
    std::deque<Anchor> points_{{0,0}};
    std::atomic<Offset> scanned_{0};
    std::exception_ptr failure_;
    std::jthread worker_;
    void scan(MappedFile::Window&, bool initial);
public:
    LineIndex(const MappedFile&, MappedFile::Window&, unsigned unit);
    void wait();
    Offset progress() const { return scanned_.load(); }
    std::optional<Offset> rank(Offset p) const;
    std::optional<Offset> select(Offset k) const;
};
}
