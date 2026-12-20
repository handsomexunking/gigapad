#pragma once
#include <string>
#include <string_view>

namespace gp {
enum class Encoding : unsigned { utf8 = 65001, utf16le = 1200, gbk = 936, gb18030 = 54936 };
struct Format {
    Encoding encoding;
    unsigned bom = 0;
    unsigned unit() const { return encoding == Encoding::utf16le ? 2 : 1; }
};
Format detect(std::string_view sample);
size_t completePrefix(std::string_view bytes, Encoding enc);
// Starts at a known character boundary. Drop only an incomplete terminal character
// when clipped, and reject invalid interior bytes or malformed complete input.
std::wstring decode(std::string_view bytes, Encoding enc, bool clipped = false);
std::string encode(std::wstring_view text, Encoding enc);
}
