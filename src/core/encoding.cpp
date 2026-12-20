#include "encoding.hpp"
#include "mapped_file.hpp"
#include <climits>
#include <cstring>

namespace gp {
namespace {
[[noreturn]] void invalid() { throw std::invalid_argument("invalid encoded text"); }
bool digit(unsigned b) { return b >= 0x30 && b <= 0x39; }
bool lead(unsigned b) { return b >= 0x81 && b <= 0xfe; }
bool high(unsigned u) { return u >= 0xd800 && u <= 0xdbff; }
bool low(unsigned u) { return u >= 0xdc00 && u <= 0xdfff; }

size_t prefix(std::string_view s, Encoding e, bool clipped, bool* four = nullptr) {
    size_t i = 0;
    auto byte = [&](size_t j) { return static_cast<unsigned char>(s[j]); };
    while (i < s.size()) {
        unsigned b = byte(i);
        if (b < 128) { ++i; continue; }
        size_t n;
        if (e == Encoding::utf8) {
            if (b < 0xc2 || b > 0xf4) invalid();
            n = b < 0xe0 ? 2 : b < 0xf0 ? 3 : 4;
            for (size_t j = 1; j < n && j < s.size()-i; ++j) {
                unsigned c = byte(i+j);
                if (c < 0x80 || c > 0xbf) invalid();
                if (j == 1 && ((b == 0xe0 && c < 0xa0) || (b == 0xed && c >= 0xa0) ||
                               (b == 0xf0 && c < 0x90) || (b == 0xf4 && c >= 0x90))) invalid();
            }
        } else {
            if (b == 0x80 && e == Encoding::gbk) { ++i; continue; }
            if (!lead(b)) invalid();
            n = 2;
            if (s.size()-i >= 2) {
                auto second = byte(i+1);
                if (e == Encoding::gb18030 && digit(second)) {
                    n = 4;
                    if (four) *four = true;
                    if (s.size()-i >= 3 && !lead(byte(i+2))) invalid();
                    if (s.size()-i >= 4 && !digit(byte(i+3))) invalid();
                } else if (second < 0x40 || second > 0xfe || second == 0x7f) invalid();
            }
        }
        if (n > s.size()-i) {
            if (!clipped) invalid();
            break;
        }
        i += n;
    }
    return i;
}

void validate(std::wstring_view w) {
    for (size_t i = 0; i < w.size(); ++i) {
        if (high(w[i])) {
            if (++i == w.size() || !low(w[i])) invalid();
        } else if (low(w[i])) invalid();
    }
}
}

size_t completePrefix(std::string_view s, Encoding e) {
    if (e == Encoding::utf16le) throw std::invalid_argument("expected multibyte encoding");
    return prefix(s, e, true);
}

Format detect(std::string_view s) {
    if (s.starts_with("\xef\xbb\xbf")) return {Encoding::utf8, 3};
    if (s.starts_with("\xff\xfe")) return {Encoding::utf16le, 2};
    size_t zeros = 0, reverse = 0;
    for (size_t i = 1; i < s.size(); i += 2) {
        zeros += s[i] == 0;
        reverse += s[i-1] == 0;
    }
    if (s.size() >= 4 && zeros > s.size()/8 && zeros > 3*reverse)
        return {Encoding::utf16le};
    try { prefix(s, Encoding::utf8, true); return {Encoding::utf8}; }
    catch (const std::invalid_argument&) {}
    bool four = false;
    try { prefix(s, Encoding::gb18030, true, &four); }
    catch (const std::invalid_argument&) {}
    return {four ? Encoding::gb18030 : Encoding::gbk};
}

std::wstring decode(std::string_view s, Encoding e, bool clipped) {
    if (s.size() > INT_MAX) throw std::length_error("decode slice");
    if (e == Encoding::utf16le) {
        if (!clipped && s.size()%2) invalid();
        std::wstring out(s.size()/2, 0);
        if (!out.empty()) std::memcpy(out.data(), s.data(), out.size()*2);
        if (clipped && !out.empty() && high(out.back())) out.pop_back();
        validate(out);
        return out;
    }
    auto n = prefix(s, e, clipped);
    if (!n) return {};
    std::wstring out(n, 0);
    int count = MultiByteToWideChar(unsigned(e), MB_ERR_INVALID_CHARS, s.data(), int(n),
                                    out.data(), int(n));
    if (!count) winError("MultiByteToWideChar");
    out.resize(count);
    return out;
}

std::string encode(std::wstring_view w, Encoding e) {
    if (w.empty()) return {};
    if (w.size() > INT_MAX/4) throw std::length_error("encode slice");
    validate(w);
    if (e == Encoding::utf16le) return {reinterpret_cast<const char*>(w.data()), w.size()*2};
    std::string out(w.size()*4, 0);
    BOOL usedDefault = FALSE;
    bool gbk = e == Encoding::gbk;
    int n = WideCharToMultiByte(unsigned(e), gbk ? WC_NO_BEST_FIT_CHARS : 0,
                                w.data(), int(w.size()), out.data(), int(out.size()),
                                nullptr, gbk ? &usedDefault : nullptr);
    if (!n) winError("WideCharToMultiByte");
    if (usedDefault) invalid();
    out.resize(n);
    return out;
}
}
