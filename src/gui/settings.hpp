#pragma once
#include "core/document.hpp"

namespace gp::ui {
struct Settings {
    int zoom=100,theme=0;
    RECT rect{};
    bool maximized=false;
    std::vector<std::wstring> recent;
    std::wstring file;
    void remember(const std::wstring&);
    void load(std::wstring directory={},std::wstring roaming={});
    void store() const;
};
void enableDpi();
UINT dpiFor(HWND hwnd=nullptr);
bool useDark(int theme);
void darkTitle(HWND,bool);
}
