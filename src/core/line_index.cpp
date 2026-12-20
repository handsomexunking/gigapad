#include "line_index.hpp"
#include <algorithm>
#include <cstring>

namespace gp {
namespace {
size_t nextLF(std::string_view s, unsigned unit) {
    size_t start = 0;
    while (start < s.size()) {
        auto p = static_cast<const char*>(std::memchr(s.data()+start, '\n', s.size()-start));
        if (!p) break;
        size_t i = p - s.data();
        if (unit == 1 || (!(i%2) && i+1 < s.size() && !s[i+1])) return i+unit;
        start = i+1;
    }
    return 0;
}
}

LineIndex::LineIndex(const MappedFile& file, MappedFile::Window& reader, unsigned unit)
    : file_(file), reader_(reader), unit_(unit) {
    scan(reader_, true);
    if (progress() == file_.size()) return;
    worker_ = std::jthread([this](std::stop_token stop) {
        try {
            MappedFile::Window window(file_);
            while (!stop.stop_requested() && progress() < file_.size()) {
                scan(window, false);
#ifdef GP_STRESS_INDEX
                // Only linked into the stress test. Yield between real scans,
                // outside the index lock and with the worker view still live.
                extern void indexCheckpoint(Offset, Offset, std::stop_token);
                indexCheckpoint(progress(),file_.size(),stop);
#endif
            }
        } catch (...) {
            std::lock_guard guard(mutex_);
            failure_ = std::current_exception();
        }
    });
}

void LineIndex::wait() {
    if (worker_.joinable()) worker_.join();
    if (failure_) std::rethrow_exception(failure_);
}

void LineIndex::scan(MappedFile::Window& window, bool initial) {
    Anchor a;
    {
        std::lock_guard guard(mutex_);
        a = points_.back();
    }
    std::vector<Anchor> batch;
    auto s = window.at(a.bytes).substr(0, 256*1024);
    // Also add byte checkpoints to bound work for extremely long lines.
    while (!s.empty() && (!initial || a.breaks < 200)) {
        auto block = s.substr(0, 65536);
        s.remove_prefix(block.size());
        while (!block.empty()) {
            auto n = nextLF(block, unit_);
            if (!n) { a.bytes += block.size(); break; }
            a.bytes += n;
            ++a.breaks;
            block.remove_prefix(n);
            if (a.breaks % 1024 == 0) batch.push_back(a);
            if (initial && a.breaks == 200) break;
        }
        if (batch.empty() || batch.back().bytes != a.bytes) batch.push_back(a);
    }
    std::lock_guard guard(mutex_);
    points_.insert(points_.end(), batch.begin(), batch.end());
    scanned_.store(a.bytes);
}

std::optional<Offset> LineIndex::rank(Offset p) const {
    Anchor a;
    {
        std::lock_guard guard(mutex_);
        if (failure_) std::rethrow_exception(failure_);
        if (p > points_.back().bytes) return {};
        a = *std::prev(std::upper_bound(points_.begin(), points_.end(), p,
            [](Offset b, Anchor x){ return b < x.bytes; }));
    }
    while (a.bytes < p) {
        auto s = reader_.at(a.bytes).substr(0, p-a.bytes);
        auto n = nextLF(s, unit_);
        if (n) ++a.breaks;
        a.bytes += n ? n : s.size();
    }
    return a.breaks;
}

std::optional<Offset> LineIndex::select(Offset k) const {
    if (!k) return 0;
    Anchor a;
    {
        std::lock_guard guard(mutex_);
        if (failure_) std::rethrow_exception(failure_);
        auto it = std::lower_bound(points_.begin(), points_.end(), k,
            [](Anchor x, Offset n){ return x.breaks < n; });
        if (it == points_.end()) return {};
        a = *std::prev(it);
    }
    while (a.breaks < k) {
        auto s = reader_.at(a.bytes);
        auto n = nextLF(s, unit_);
        if (!n) {
            if (s.empty()) throw std::logic_error("invalid line index");
            a.bytes += s.size();
        } else {
            ++a.breaks;
            a.bytes += n;
        }
    }
    return a.bytes;
}
}
