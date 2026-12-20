#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace gp {
struct CsvRecord {
    std::vector<std::wstring> fields;
    bool complete;
};
CsvRecord parseCsv(std::wstring_view input,wchar_t separator=L',');
wchar_t detectSeparator(std::wstring_view sample);
size_t displayWidth(std::wstring_view field);
}
