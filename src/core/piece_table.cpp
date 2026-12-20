#include "piece_table.hpp"
#include <algorithm>
#include <limits>
#include <utility>

namespace gp {
PieceTable::PieceTable(MappedFile::Window& original, Offset size, unsigned unit)
    : unit_(unit), original_(original) {
    if (unit != 1 && unit != 2) throw std::invalid_argument("unit");
    if (size) root_ = node({0,0,size});
}

void PieceTable::Node::update() {
    bytes = PieceTable::bytes(left) + piece.len + PieceTable::bytes(right);
    breaks.reset();
}

PieceTable::Tree PieceTable::node(Piece p) {
    seed_ ^= seed_ << 13;
    seed_ ^= seed_ >> 17;
    seed_ ^= seed_ << 5;
    return std::make_unique<Node>(p, seed_);
}

PieceTable::Tree PieceTable::merge(Tree a, Tree b) {
    if (!a) return b;
    if (!b) return a;
    if (a->priority > b->priority) {
        a->right = merge(std::move(a->right), std::move(b));
        a->update();
        return a;
    }
    b->left = merge(std::move(a), std::move(b->left));
    b->update();
    return b;
}

std::pair<PieceTable::Tree,PieceTable::Tree>
PieceTable::split(Tree t, Offset pos, Tree& spare) {
    if (!pos) return {nullptr, std::move(t)};
    if (pos == bytes(t)) return {std::move(t), nullptr};
    auto left = bytes(t->left);
    auto end = left + t->piece.len;
    if (pos <= left) {
        auto [a,b] = split(std::move(t->left), pos, spare);
        t->update();
        return {std::move(a), merge(std::move(b), std::move(t))};
    }
    if (pos >= end) {
        auto [a,b] = split(std::move(t->right), pos-end, spare);
        t->update();
        return {merge(std::move(t), std::move(a)), std::move(b)};
    }
    spare->piece = {t->piece.source, t->piece.start + (pos-left), end-pos};
    spare->piece.lastRank = t->piece.lastRank;
    t->piece.lastRank.reset();
    spare->update();
    t->piece.len = pos-left;
    auto after = std::move(t->right);
    t->update();
    return {std::move(t), merge(std::move(spare), std::move(after))};
}

// Preallocate both potential split nodes before modifying the live tree.
// History owns the removed subtree, so even a multi-GB deletion needs no copy.
void PieceTable::exchange(Edit& edit) {
    auto first = node({}), second = node({});
    auto [a,tail] = split(std::move(root_), edit.pos, first);
    auto [old,b] = split(std::move(tail), edit.length, second);
    edit.length = bytes(edit.other);
    root_ = merge(merge(std::move(a), std::move(edit.other)), std::move(b));
    edit.other = std::move(old);
}

bool PieceTable::transfer(std::deque<Edit>& from, std::deque<Edit>& to) {
    if (from.empty()) return false;
    to.emplace_back();
    try { exchange(from.back()); }
    catch (...) { to.pop_back(); throw; }
    to.back() = std::move(from.back());
    from.pop_back();
    return true;
}

void PieceTable::replace(Offset pos, Offset erased, std::string_view text) {
    if (pos > size() || erased > size()-pos) throw std::out_of_range("replace");
    if (pos%unit_ || erased%unit_ || text.size()%unit_) throw std::invalid_argument("unaligned");
    if (text.size() > std::numeric_limits<Offset>::max() - (size()-erased))
        throw std::length_error("document");
    if (!erased && text.empty()) return;
    Tree inserted;
    if (!text.empty()) {
        Segment seg{std::string(text), {}};
        for (size_t i = 0; i < text.size(); i += unit_)
            if (text[i] == '\n' && (unit_ == 1 || text[i+1] == 0)) seg.ends.push_back(i+unit_);
        add_.push_back(std::move(seg));
        inserted = node({add_.size(),0,text.size()});
    }
    undo_.push_back({pos, erased, std::move(inserted)});
    try { exchange(undo_.back()); }
    catch (...) { undo_.pop_back(); throw; }
    redo_.clear();
}

// Construct the changed interval off-tree. Unchanged spans borrow the
// original segment, so one exchange records the entire column operation.
void PieceTable::replaceMany(const std::vector<Splice>& changes) {
    if (changes.empty()) return;
    Offset begin=changes.front().begin, cursor=begin;
    Tree result;
    size_t oldCount=add_.size();
    try {
        for (auto& c:changes) {
            if (c.begin<cursor || c.end<c.begin || c.end>size() ||
                (c.begin|c.end|c.bytes.size())%unit_) throw std::invalid_argument("invalid splice");
            while (cursor<c.begin) {
                auto t=root_.get();
                Offset p=cursor;
                while (t) {
                    Offset left=bytes(t->left);
                    if (p<left) { t=t->left.get(); continue; }
                    p-=left;
                    if (p<t->piece.len) break;
                    p-=t->piece.len;
                    t=t->right.get();
                }
                if (!t) throw std::logic_error("missing span");
                auto n=std::min(c.begin-cursor,t->piece.len-p);
                result=merge(std::move(result),node({t->piece.source,t->piece.start+p,n}));
                cursor+=n;
            }
            if (!c.bytes.empty()) {
                Segment seg{c.bytes,{}};
                for (size_t i=0;i<c.bytes.size();i+=unit_)
                    if (c.bytes[i]=='\n' && (unit_==1 || !c.bytes[i+1])) seg.ends.push_back(i+unit_);
                add_.push_back(std::move(seg));
                result=merge(std::move(result),node({add_.size(),0,c.bytes.size()}));
            }
            cursor=c.end;
        }
        undo_.push_back({begin,cursor-begin,std::move(result)});
        try { exchange(undo_.back()); }
        catch (...) { undo_.pop_back(); throw; }
        redo_.clear();
    } catch (...) {
        add_.resize(oldCount);
        throw;
    }
}

void PieceTable::append(const Tree& t, Offset pos, Offset len, std::string& out,
                        MappedFile::Window& view) const {
    if (!len) return;
    auto left = bytes(t->left);
    if (pos < left) {
        auto n = std::min(len, left-pos);
        append(t->left, pos, n, out, view);
        len -= n;
        pos += n;
    }
    if (!len) return;
    pos -= left;
    const auto& p = t->piece;
    while (len && pos < p.len) {
        auto start = p.start + pos;
        auto span = p.source ? std::string_view(add_[p.source-1].data).substr(start)
                             : view.at(start);
        auto n = std::min({len, p.len-pos, Offset(span.size())});
        if (!n) throw std::logic_error("missing source");
        out.append(span.data(), n);
        len -= n;
        pos += n;
    }
    if (len) append(t->right, pos-p.len, len, out, view);
}

std::string PieceTable::read(Offset pos, Offset len) const {
    std::string result;
    readInto(pos,len,result,original_);
    return result;
}

void PieceTable::readInto(Offset pos, Offset len, std::string& out, MappedFile::Window& view) const {
    if (pos > size() || len > size()-pos) throw std::out_of_range("read");
    out.clear();
    out.reserve(len);
    append(root_, pos, len, out, view);
}

PieceTable::Count PieceTable::rank(const Piece& p, Offset delta, const LineIndex& idx) const {
    if (!p.source) {
        // Unchanged endpoints keep their ranks across treap rotations. Do not
        // remap distant source windows each time a neighboring piece changes.
        if (delta && delta != p.len) return idx.rank(p.start+delta);
        Count& cached = delta ? p.lastRank : p.firstRank;
        if (!cached) cached = idx.rank(p.start+delta);
        return cached;
    }
    auto& ends = add_[p.source-1].ends;
    return std::upper_bound(ends.begin(), ends.end(), p.start+delta)-ends.begin();
}

// Cache only complete counts. A foreground query never waits for unindexed bytes.
PieceTable::Count PieceTable::total(const Tree& t, const LineIndex& idx) const {
    if (!t) return 0;
    if (t->breaks) return t->breaks;
    const auto& p = t->piece;
    auto end = rank(p, p.len, idx);
    if (!end) return {};
    auto left = total(t->left, idx), right = total(t->right, idx);
    if (!left || !right) return {};
    return t->breaks = *left + (*end - *rank(p,0,idx)) + *right;
}

PieceTable::Count PieceTable::lineOf(Offset pos, const LineIndex& idx) const {
    if (pos > size()) throw std::out_of_range("lineOf");
    Offset count = 0;
    for (auto t = root_.get(); t && pos;) {
        auto left = bytes(t->left);
        if (pos <= left) { t = t->left.get(); continue; }
        auto prefix = total(t->left, idx);
        const auto& p = t->piece;
        pos -= left;
        auto end = rank(p, std::min(pos,p.len), idx);
        if (!prefix || !end) return {};
        count += *prefix + (*end - *rank(p,0,idx));
        if (pos <= p.len) break;
        pos -= p.len;
        t = t->right.get();
    }
    return count;
}

Offset PieceTable::indexedBreaks(const LineIndex& idx) const {
    // Count the contiguous indexed prefix of the logical document, including
    // inserts and excluding deleted spans, without waiting on the scanner.
    Offset count = 0;
    for (auto t = root_.get(); t;) {
        auto left = total(t->left, idx);
        if (!left) { t = t->left.get(); continue; }
        count += *left;
        const auto& p = t->piece;
        auto start = rank(p,0,idx);
        if (!start) break;
        auto end = rank(p,p.len,idx);
        if (!end) {
            count += *idx.rank(std::min(idx.progress(), p.start+p.len)) - *start;
            break;
        }
        count += *end - *start;
        t = t->right.get();
    }
    return count;
}

PieceTable::Count PieceTable::lineStart(Offset n, const LineIndex& idx) const {
    if (!n) return 0;
    Offset base = 0;
    for (auto t = root_.get(); t;) {
        auto left = total(t->left, idx);
        if (!left || n <= *left) { t = t->left.get(); continue; }
        base += bytes(t->left);
        n -= *left;
        const auto& p = t->piece;
        auto start = rank(p, 0, idx);
        if (!start) return {};
        auto end = rank(p, p.len, idx);
        if (!end || n <= *end-*start) {
            if (n > UINT64_MAX-*start) return {};
            auto target = *start+n;
            Count at = p.source ? Count(add_[p.source-1].ends[target-1]) : idx.select(target);
            if (!at || *at-p.start > p.len) return {};
            return base + (*at-p.start);
        }
        n -= *end-*start;
        base += p.len;
        t = t->right.get();
    }
    return {};
}
}
