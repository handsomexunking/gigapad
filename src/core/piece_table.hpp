#pragma once
#include "line_index.hpp"
#include <deque>
#include <memory>
#include <string>

namespace gp {
// Single foreground owner. Source 0 is the original file and sources 1..N
// are immutable segments of the append-only add buffer.
struct Splice { Offset begin,end; std::string bytes; };
class PieceTable {
    using Count = std::optional<Offset>;
    struct Piece {
        size_t source;
        Offset start, len;
        mutable Count firstRank{}, lastRank{};
    };
    struct Node;
    using Tree = std::unique_ptr<Node>;
    struct Node {
        Piece piece;
        unsigned priority;
        Offset bytes;
        Tree left, right;
        mutable Count breaks;
        Node(Piece p, unsigned key) : piece(p), priority(key), bytes(p.len) {}
        void update();
    };
    struct Edit { Offset pos, length; Tree other; };
    struct Segment { std::string data; std::vector<Offset> ends; };
    std::deque<Segment> add_;
    std::deque<Edit> undo_, redo_;
    Tree root_;
    unsigned seed_ = 0x315ca087;
    unsigned unit_;
    MappedFile::Window& original_;

    static Offset bytes(const Tree& t) { return t ? t->bytes : 0; }
    Tree node(Piece p);
    static Tree merge(Tree a, Tree b);
    static std::pair<Tree,Tree> split(Tree t, Offset pos, Tree& spare);
    void exchange(Edit& edit);
    bool transfer(std::deque<Edit>& from, std::deque<Edit>& to);
    Count rank(const Piece& p, Offset delta, const LineIndex& index) const;
    Count total(const Tree& t, const LineIndex& index) const;
    void append(const Tree&, Offset, Offset, std::string&, MappedFile::Window&) const;
public:
    PieceTable(MappedFile::Window& original, Offset size, unsigned unit = 1);
    Offset size() const { return bytes(root_); }
    std::string read(Offset pos, Offset length) const;
    MappedFile::Window stream() const { return original_.stream(); }
    void readInto(Offset pos, Offset len, std::string& out, MappedFile::Window& view) const;
    void replace(Offset pos, Offset erased, std::string_view text);
    void replaceMany(const std::vector<Splice>& changes);
    bool undo() { return transfer(undo_, redo_); }
    bool redo() { return transfer(redo_, undo_); }
    bool modified() const { return !undo_.empty(); }
    Count lineStart(Offset zeroBased, const LineIndex& index) const;
    Count lineOf(Offset pos, const LineIndex& index) const;
    Offset indexedBreaks(const LineIndex& index) const;
};
}
