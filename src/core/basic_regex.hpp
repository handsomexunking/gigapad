#pragma once
#include "search_engine.hpp"
#include <functional>

namespace gp {
// A streaming finite-state matcher. A state contains the earliest byte offset
// of an active prefix. No recursion, backtracking or input-sized line buffers.
class BasicRegex {
    struct Token {
        bool optional=false, repeat=false, invert=false, dot=false;
        std::vector<std::pair<char32_t,char32_t>> ranges;
        bool accepts(char32_t ch) const;
    };
    static constexpr Offset absent=UINT64_MAX;
    std::vector<Token> tokens_;
    std::vector<Offset> active_,next_;
    bool bol_=false, eol_=false, atStart_=true, cr_=false, exact_;
    std::optional<Match> pending_;
    std::function<void(Match)> report_;
    void emit();
public:
    BasicRegex(const Query&,std::function<void(Match)> report);
    void step(char32_t ch,Offset pos);
    void finish(Offset end);
};
}
