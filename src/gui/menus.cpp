#include "window.hpp"

namespace gp::ui {
void Window::popup(Action action,POINT at) {
    HMENU root=CreatePopupMenu();
    if (!root) winError("CreatePopupMenu");
    auto item=[](HMENU m,int id,const wchar_t* text,bool enabled=true,bool checked=false) {
        AppendMenuW(m,MF_STRING|(enabled?0:MF_GRAYED)|(checked?MF_CHECKED:0),id,text);
    };
    auto group=[](HMENU m,const wchar_t* text) {
        HMENU child=CreatePopupMenu();
        AppendMenuW(m,MF_POPUP,UINT_PTR(child),text);
        return child;
    };
    auto line=[&]{ AppendMenuW(root,MF_SEPARATOR,0,nullptr); };
    auto encodings=[&](HMENU m) {
        const wchar_t* names[]={L"UTF-8",L"UTF-8 (BOM)",L"GBK (CP936)",L"GB18030 (CP54936)",L"UTF-16LE"};
        for (int id:{interpretFirst,convertFirst,exportFirst}) {
            auto sub=group(m,id==interpretFirst?L"重新解释文件":id==convertFirst?L"转换并保存":L"转换并另存为…");
            for (int i=0;i<5;++i)
                item(sub,id+i,names[i],(id!=interpretFirst || !editor->doc.path().empty()) &&
                     (id!=convertFirst || !locked));
        }
    };
    auto delimiters=[&](HMENU m) {
        const wchar_t* labels[]={L"逗号  ,",L"制表符  Tab",L"分号  ;",L"竖线  |"};
        for (int i=0;i<4;++i) item(m,sepComma+i,labels[i],true,separator==L",\t;|"[i]);
    };
    if (action==menu) {
        item(root,newFile,L"新建\tCtrl+N");
        item(root,openFile,L"打开…\tCtrl+O");
        auto recent=group(root,L"最近打开");
        if (settings.recent.empty()) item(recent,0,L"暂无记录",false);
        for (size_t i=0;i<settings.recent.size();++i) {
            auto name=settings.recent[i];
            for (size_t j=0;(j=name.find(L'&',j))!=name.npos;j+=2) name.insert(j,1,L'&');
            item(recent,recentFirst+int(i),name.c_str());
        }
        item(root,reloadFile,L"重新加载",!editor->doc.path().empty());
        item(root,saveFile,L"保存\tCtrl+S",!locked);
        item(root,toggleLock,L"只读锁定\tCtrl+Shift+R",true,locked);
        item(root,saveAs,L"另存为…\tCtrl+Shift+S");
        encodings(group(root,L"文件编码"));
        line();
        item(root,findText,L"查找\tCtrl+F");
        item(root,findReplace,L"查找和替换\tCtrl+H",!locked);
        item(root,exportMatches,L"导出命中行…",canExport());
        item(root,goLine,L"转到行\tCtrl+G");
        item(root,toggleCsv,L"CSV 只读视图\tCtrl+Shift+C",true,csv);
        if (csv) delimiters(group(root,L"列分隔符"));
        line();
        auto themes=group(root,L"主题");
        item(themes,themeAuto,L"跟随系统",true,!settings.theme);
        item(themes,themeLight,L"浅色",true,settings.theme==1);
        item(themes,themeDark,L"深色",true,settings.theme==2);
    } else if (action==eolMenu) {
        item(root,inputCRLF,L"后续输入使用 CRLF",true,editor->newline.size()==2);
        item(root,inputLF,L"后续输入使用 LF",true,editor->newline.size()==1);
        line();
        item(root,saveCRLF,L"转换为 CRLF 并保存",!locked);
        item(root,saveLF,L"转换为 LF 并保存",!locked);
        item(root,saveAsCRLF,L"转换为 CRLF 并另存为…");
        item(root,saveAsLF,L"转换为 LF 并另存为…");
    } else if (action==encodingMenu) encodings(root);
    else if (action==separatorMenu) delimiters(root);
    else if (csv) {
        item(root,cellCopy,L"复制单元格\tCtrl+C");
        item(root,copyRow,L"复制整行");
        item(root,editRow,L"在纯文本中定位此行");
    } else {
        bool selected=editor->box || !editor->sel.empty();
        item(root,undoEdit,L"撤销\tCtrl+Z",!locked && editor->canUndo());
        item(root,redoEdit,L"重做\tCtrl+Y",!locked && editor->canRedo());
        line();
        item(root,cutText,L"剪切\tCtrl+X",!locked && selected);
        item(root,copyText,L"复制\tCtrl+C",selected);
        item(root,pasteText,L"粘贴\tCtrl+V",!locked && IsClipboardFormatAvailable(CF_UNICODETEXT));
        item(root,selectText,L"全选\tCtrl+A");
        item(root,copyRow,L"复制当前行");
    }
    auto id=TrackPopupMenu(root,TPM_RIGHTBUTTON|TPM_RETURNCMD|TPM_NONOTIFY,at.x,at.y,0,hwnd,nullptr);
    DestroyMenu(root);
    if (id) invoke(Action(id));
}
void Window::context(POINT at) {
    if (saving || !editor) return;
    if (at.x==-1 && at.y==-1) {
        at=caretPoint;
        ClientToScreen(hwnd,&at);
    }
    auto local=at;
    ScreenToClient(hwnd,&local);
    float y=local.y/scale,x=local.x/scale;
    if (y<toolbar || y>=height-status) return;
    SetFocus(hwnd);
    if (csv) {
        selectCell(x,y);
        if (!cellLine) return;
    } else if (editor->sel.empty() && !editor->box) hit(x,y,false);
    popup(none,at);
}
void Window::theme() {
    dark=useDark(settings.theme);
    darkTitle(hwnd,dark);
    if (field) InvalidateRect(field,nullptr,TRUE);
    if (replacement) InvalidateRect(replacement,nullptr,TRUE);
    invalidate();
}
unsigned Window::color(unsigned v) const {
    if (!dark) return v;
    switch (v) {
    case 0xffffff: case 0x192e47: return 0xe4ebf5;
    case 0x5b7085: case 0x61788e: return 0x9aacc4;
    case 0x9daebf: return 0x7487a0;
    case 0x135fc4: case 0x14559e: case 0x104e95: return 0x80bdff;
    case 0xf7f9fc: case 0xf4f7fb: return 0x192433;
    case 0xf6f9fc: return 0x15202c;
    case 0xdce4ee: case 0xdce5ef: case 0xe2e9f0: case 0xcbd9e8:
    case 0xd6e0ea: case 0xd2deed: return 0x334357;
    case 0xeaf1fa: case 0xf0f6ff: return 0x1e3046;
    case 0x9abce2: case 0x83aada: return 0x48688e;
    case 0xddeafa: case 0xe0edff: case 0xd4e3f7: return 0x223d5e;
    case 0x274969: case 0x173962: return 0xc4d9f2;
    case 0xffda76: return 0x765119;
    case 0xbddaff: return 0x24558a;
    case 0x1b354f: return 0x1b3049;
    default: return v;
    }
}
}
