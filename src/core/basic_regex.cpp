#include "basic_regex.hpp"
#include <algorithm>

namespace gp {
namespace {
[[noreturn]] void invalid() { throw std::invalid_argument("invalid or unsupported regex"); }
char32_t fold(char32_t c) {
    if (c<128) return c>=U'A' && c<=U'Z'?c+32:c;
    if (c>0xffff || (c>=0x3000 && c<=0x9fff)) return c;
    wchar_t in=wchar_t(c), out;
    return LCMapStringW(LOCALE_INVARIANT,LCMAP_LOWERCASE,&in,1,&out,1) ? out : c;
}
}

bool BasicRegex::Token::accepts(char32_t ch) const {
    if (dot) return ch!='\r' && ch!='\n';
    for (auto [a,b]:ranges) if (ch>=a && ch<=b) return !invert;
    return invert;
}

BasicRegex::BasicRegex(const Query& q,std::function<void(Match)> report)
    : exact_(q.matchCase), report_(std::move(report)) {
    std::u32string p;
    for (size_t i=0;i<q.text.size();++i) {
        char32_t c=q.text[i];
        if (c>=0xd800 && c<=0xdbff) {
            if (++i>=q.text.size() || q.text[i]<0xdc00 || q.text[i]>0xdfff) invalid();
            c=0x10000+((c-0xd800)<<10)+(q.text[i]-0xdc00);
        }
        p+=c;
    }
    size_t i=0;
    auto eat=[&](char32_t c) {
        if (i==p.size() || p[i]!=c) return false;
        ++i;
        return true;
    };
    auto literal=[&] {
        if (i==p.size()) invalid();
        char32_t c=p[i++];
        if (c=='\\') {
            if (i==p.size()) invalid();
            c=p[i++];
            if (c=='n') c='\n';
            else if (c=='r') c='\r';
            else if (c=='t') c='\t';
        }
        return exact_ ? c : fold(c);
    };
    auto number=[&] {
        unsigned n=0;
        if (i==p.size() || p[i]<'0' || p[i]>'9') invalid();
        while (i<p.size() && p[i]>='0' && p[i]<='9') {
            n=n*10+p[i++]-'0';
            if (n>256) invalid();
        }
        return n;
    };
    bol_=eat('^');
    while (i<p.size()) {
        if (i+1==p.size() && eat('$')) { eol_=true; break; }
        Token t;
        if (eat('.')) t.dot=true;
        else if (eat('[')) {
            t.invert=eat('^');
            while (i<p.size() && p[i]!=']') {
                auto a=literal(), b=a;
                if (i+1<p.size() && p[i+1]!=']' && eat('-')) b=literal();
                if (a>b) invalid();
                t.ranges.emplace_back(a,b);
            }
            if (t.ranges.empty() || !eat(']')) invalid();
        } else if (p[i]=='\\' && i+1<p.size() &&
                   std::u32string_view(U"dDwWsS").find(p[i+1])!=p.npos) {
            auto c=p[i+1];
            i+=2;
            t.invert=c<'a';
            if (fold(c)=='d') t.ranges={{'0','9'}};
            if (fold(c)=='w') t.ranges={{'0','9'},{'a','z'},{'A','Z'},{'_','_'}};
            if (fold(c)=='s') t.ranges={{9,13},{32,32}};
        } else {
            if (std::u32string_view(U"^$*+?{}()|").find(p[i])!=p.npos) invalid();
            auto c=literal();
            t.ranges.emplace_back(c,c);
        }
        unsigned min=1,max=1;
        if (eat('*')) { min=0; t.repeat=true; }
        else if (eat('+')) t.repeat=true;
        else if (eat('?')) min=0;
        else if (eat('{')) {
            min=max=number();
            if (eat(',')) {
                if (i<p.size() && p[i]=='}') { t.repeat=true; max=std::max(1u,min); }
                else max=number();
            }
            if (max<min || !eat('}')) invalid();
        }
        if (tokens_.size()+max>256) invalid();
        for (unsigned j=0;j<max;++j) {
            tokens_.push_back(t);
            tokens_.back().optional=j>=min;
            tokens_.back().repeat=t.repeat && j+1==max;
        }
    }
    if (tokens_.empty()) invalid();
    active_.assign(tokens_.size()+1,absent);
    next_=active_;
}

void BasicRegex::emit() {
    report_(*pending_);
    for (auto& pos:active_) if (pos<pending_->end) pos=absent;
    pending_.reset();
}

void BasicRegex::step(char32_t ch,Offset pos) {
    if (!exact_) ch=fold(ch);
    if (!bol_ || atStart_) active_[0]=std::min(active_[0],pos);
    std::fill(next_.begin(),next_.end(),absent);
    const size_t n=tokens_.size();
    for (size_t i=0;i<n;++i) {
        auto start=active_[i];
        if (start==absent) continue;
        const auto& t=tokens_[i];
        if (t.optional) active_[i+1]=std::min(active_[i+1],start);
        if (t.accepts(ch)) {
            next_[i+1]=std::min(next_[i+1],start);
            if (t.repeat) next_[i]=std::min(next_[i],start);
        }
    }
    if (active_[n]<pos && (!eol_ || ch=='\r' || (ch=='\n' && !cr_))) {
        if (!pending_ || active_[n]<=pending_->begin) pending_=Match{active_[n],pos};
    }
    active_.swap(next_);
    if (pending_ && *std::min_element(active_.begin(),active_.end())>pending_->begin) emit();
    cr_=ch=='\r';
    atStart_=ch=='\n';
}

void BasicRegex::finish(Offset end) {
    for (size_t i=0;i<tokens_.size();++i)
        if (tokens_[i].optional) active_[i+1]=std::min(active_[i+1],active_[i]);
    if (active_.back()<end && (!pending_ || active_.back()<=pending_->begin))
        pending_=Match{active_.back(),end};
    if (pending_) emit();
}
}
