#pragma once
#include "editor.hpp"
#include "settings.hpp"
#include "core/csv_view.hpp"
#include "core/search_engine.hpp"
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <chrono>
#include <cmath>

namespace gp::ui {
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;
enum Action { none, openFile, saveFile, undoEdit, redoEdit, smaller, normal, larger,
              toggleCsv, findText, goLine, matchCase, useRegex, previousHit, nextHit, closeBar,
              findReplace, replaceOne, replaceAll, newFile, saveAs, menu, encodingMenu, separatorMenu,
              copyText, cutText, pasteText, selectText, copyRow, cellCopy, editRow, reloadFile,
              themeAuto, themeLight, themeDark, sepComma, sepTab, sepSemi, sepPipe,
              exportMatches, toggleLock, eolMenu, inputCRLF, inputLF,
              saveCRLF, saveLF, saveAsCRLF, saveAsLF,
              recentFirst=50, interpretFirst=70, convertFirst=80, exportFirst=90 };
enum class Bar { hidden, find, line, replace };
struct Button { Action action; float x, width; const wchar_t* label; };
struct Visible { Row row; ComPtr<IDWriteTextLayout> layout; };
constexpr float status = 30;
constexpr UINT savedMessage = WM_APP+1;

struct Window {
    HWND hwnd{};
    std::unique_ptr<Editor> editor;
    Settings settings;
    bool dark=false,checking=false;
    bool locked=false,attributeLock=false,headerDefault=false;
    ULONGLONG noticeUntil=0,exportStart=0;
    std::wstring notice;
    void notify(std::wstring text,unsigned ms=2700);
    bool blocked();
    void toggleReadOnly();
    void exportLines();
    bool canExport() const;
    std::wstring destination(bool exporting);
    wchar_t separator=L',';
    bool sampled=false;
    std::optional<Offset> cellLine;
    size_t cellColumn=0;
    std::wstring cell,header;
    bool csv=false;
    std::vector<std::pair<Offset,CsvRecord>> grid;
    std::vector<float> columns;
    float toolbar=46;
    Bar bar=Bar::hidden;
    HWND field{},replacement{};
    std::wstring replaceText;
    std::optional<Offset> resume;
    bool columnDrag=false;
    HFONT fieldFont{};
    Query query;
    std::unique_ptr<Search> search;
    std::optional<Offset> hitIndex, pendingLine;
    int direction=0;
    bool updated=false;
    std::wstring feedback;
    ULONGLONG debounce=0;
    std::wstring name;
    ComPtr<ID2D1Factory> factory;
    ComPtr<IDWriteFactory> write;
    ComPtr<ID2D1HwndRenderTarget> target;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<IDWriteTextFormat> font, ui, heading;
    std::vector<Visible> visible;
    float scale = 1, width = 0, height = 0, gutter = 52, horizontal = 0, extent = 0;
    int zoom = 100, wheel = 0;
    Offset top = 0, lines = 1, lastProgress = 0;
    bool reveal = false, dragging = false, focused = false, caretVisible = false;
    bool pendingEnd = false, firstFrame = false;
    wchar_t high = 0;
    Action hover = none;
    POINT caretPoint{};
    Clock::time_point started;
    double openMs = 0;
    std::wstring deferredOpen;
    std::optional<Format> deferredFormat;
    bool closing=false, creating=false, saving=false, committed=false;
    Output output;
    WriteState writeState;
    std::unique_ptr<Search> writeHits;
    std::exception_ptr saveError;
    std::atomic<bool> saveReady{false};
    std::jthread writer; // joins before editor destruction

    float em() const { return zoom * .16f; }
    float lineHeight() const { return std::ceil(em()*1.48f); }
    unsigned page() const { return unsigned(std::max(1.f,(height-toolbar-status)/lineHeight())); }
    Offset lastTop() const { return lines > page() ? lines-page() : 0; }
    float contentWidth() const { return std::max(1.f,width-gutter-22); }
    bool dirty() const { return editor && editor->canUndo(); }
    bool fieldOwnsInput() const { return field && GetFocus()!=hwnd; }
    void theme();
    unsigned color(unsigned) const;
    void popup(Action action,POINT at);
    void context(POINT at);
    void sampleSeparator();
    void selectCell(float x,float y);
    void clipboard(std::wstring_view text);
    void replaceMatch(bool all);
    void checkExternal();
    void layoutCsv();
    void drawCsv();
    void csvKey(UINT code,bool ctrl);
    void switchCsv();
    void showBar(Bar mode);
    void sizeBar();
    void drawBar();
    Action barButton(float x,float y) const;
    void fieldChanged();
    void resetSearch();
    void submit(int step);
    void poll();
    void jump(Offset n);
    std::vector<Button> buttons() const;
    Action buttonAt(float x,float y) const;
    void resources();
    void prepareTarget();
    void setFont();
    void resize();
    void discard();
    void rect(float x,float y,float w,float h,unsigned rgb,float radius=0);
    void label(std::wstring_view s,float x,float y,float w,float h,unsigned rgb,
               IDWriteTextFormat* f=nullptr,DWRITE_TEXT_ALIGNMENT align=DWRITE_TEXT_ALIGNMENT_LEADING);
    void paint();
    void layout();
    void drawRows();
    float statusShift() const { return width<(csv?970:870)?94.f:0.f; }
    void drawStatus();
    void scrollbars();
    void scroll(int bar, int command);
    void scrollTo(Offset line);
    void setZoom(int value);
    void invalidate(bool follow=false);
    void updateCaret(bool show,float x=0,float y=0);
    void positionIme();
    void hit(float x,float y,bool extend);
    void title();
    void load(const std::wstring& path,std::optional<Format> fmt={});
    void askOpen();
    void request(std::wstring path,bool blank=false,std::optional<Format> fmt={});
    void save(bool as=false,std::optional<Format> convert={},bool all=false,Eol eol=Eol::keep);
    void startWrite();
    void finishSave();
    void invoke(Action a);
    void copy(bool cut);
    void paste();
    void key(UINT code);
    void input(std::wstring_view text);
    LRESULT message(UINT msg, WPARAM w, LPARAM l);
};
}
