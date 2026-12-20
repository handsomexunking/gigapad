#include "csv_view.hpp"
#include <utility>

namespace gp {
CsvRecord parseCsv(std::wstring_view input,wchar_t separator) {
    enum State { start, plain, quoted, closed } state = start;
    CsvRecord record{{},true};
    std::wstring field;
    for (wchar_t c : input) {
        if (state==quoted) {
            if (c==L'"') state=closed;
            else field+=c;
        } else if (c==separator) {
            record.fields.push_back(std::move(field));
            field.clear();
            state=start;
        } else if (c==L'\r' || c==L'\n') break;
        else if (c==L'"' && state!=plain) {
            if (state==closed) field+=L'"';
            state=quoted;
        } else {
            field+=c;
            state=plain;
        }
    }
    record.fields.push_back(std::move(field));
    record.complete=state!=quoted;
    return record;
}

wchar_t detectSeparator(std::wstring_view sample) {
    // Count separators outside quoted cells. Prefer consistent row widths.
    unsigned best=0;
    wchar_t result=L',';
    for (wchar_t sep:std::wstring_view(L",\t;|")) {
        unsigned fields=0,first=0,rows=0,aligned=0;
        bool quoted=false;
        for (wchar_t c:sample) {
            if (c==L'"') quoted=!quoted;
            else if (!quoted && c==sep) ++fields;
            else if (!quoted && c==L'\n') {
                if (!rows) first=fields;
                if (fields && fields==first) ++aligned;
                fields=0;
                if (++rows==64) break;
            }
        }
        unsigned score=rows ? aligned*65536+first : fields;
        if (score>best) { best=score; result=sep; }
    }
    return result;
}

size_t displayWidth(std::wstring_view text) {
    size_t width=0;
    for (wchar_t c:text) {
        if (c==L'\t') { width+=4-width%4; continue; }
        if ((c>=0xdc00 && c<=0xdfff) || (c>=0x300 && c<=0x36f) || c==0xfe0f) continue;
        bool wide=(c>=0x1100 && c<=0x115f) || (c>=0x2e80 && c<=0xa4cf) ||
                  (c>=0xac00 && c<=0xd7a3) || (c>=0xd800 && c<=0xdbff) ||
                  (c>=0xf900 && c<=0xfaff) || (c>=0xfe10 && c<=0xfe6f) ||
                  (c>=0xff01 && c<=0xff60) || (c>=0xffe0 && c<=0xffe6);
        width+=wide ? 2 : 1;
    }
    return width;
}
}
