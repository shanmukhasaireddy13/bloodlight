// Included by winui_win.c to share its hotkey, clipboard and tray dispatch.
// No polling or worker UI calls. Blood supplies a complete frame per state change.
enum { P_QUERY=1, P_UP, P_DOWN, P_ENTER, P_ESCAPE, P_CLEAR, P_TRAY, P_HOVER,
       P_SYNC, P_CLIP, P_DPI, P_ROW=100 };
enum { SEARCH, LENS, GLYPH, TITLE, CAPTION, VALUE, FONT_COUNT };
static struct {
    HWND window, edit;
    WNDPROC edit_proc;
    HDC dc;
    HBITMAP bitmap;
    HFONT fonts[FONT_COUNT];
    HICON icons[128]; // Same slot limit as icons.blood, indexed from 1 at the ABI.
    HBRUSH bg;
    COLORREF paper, ink, muted, accent;
    int dpi, w, h, rows;
    RECT hit[8], clear;
    bool clip, setting, changed, redraw, composing;
    int event;
} panel;

static int px(int pt) { return MulDiv(pt, panel.dpi, 96); }
static bool panel_owns(HWND hwnd) { return hwnd && hwnd == panel.window; }
static int panel_hit(HWND hwnd, POINT pt) {
    if (!panel_owns(hwnd)) return -1;
    for (int i=0; i<panel.rows; ++i) if (PtInRect(&panel.hit[i], pt)) return i;
    return -1;
}

static COLORREF mix_color(COLORREF a, COLORREF b, int percent) {
    int inv = 100-percent;
    return RGB((GetRValue(a)*inv+GetRValue(b)*percent)/100,
               (GetGValue(a)*inv+GetGValue(b)*percent)/100,
               (GetBValue(a)*inv+GetBValue(b)*percent)/100);
}

static void panel_fonts(void) {
    int dpi = (int)GetDpiForWindow(panel.window);
    if (dpi < 96) dpi = 96;
    if (panel.dpi == dpi) return;
    panel.dpi = dpi;
    const int sizes[] = {42,38,34,27,23,56}; // twice the logical size
    for (int i=0; i<FONT_COUNT; i++) {
        HFONT old = panel.fonts[i];
        panel.fonts[i] = CreateFontW(-MulDiv(sizes[i],dpi,192),0,0,0,
            i==TITLE ? FW_MEDIUM : FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,
            CLEARTYPE_QUALITY,0,i==LENS || i==GLYPH ? L"Segoe Fluent Icons" : L"Segoe UI");
        if (i==SEARCH) SendMessageW(panel.edit, WM_SETFONT, (WPARAM)panel.fonts[i], FALSE);
        if (old) DeleteObject(old);
    }
}

// Keep Windows editing, selection, IME and undo. Paint the hint even while focused.
static LRESULT CALLBACK panel_edit(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m==WM_IME_STARTCOMPOSITION) panel.composing=true;
    if (m==WM_IME_ENDCOMPOSITION) panel.composing=false;
    if (m==WM_CHAR && w==1) { SendMessageW(h,EM_SETSEL,0,-1); return 0; }
    LRESULT ret = CallWindowProcW(panel.edit_proc,h,m,w,l);
    if (m==WM_PAINT && !panel.composing && !GetWindowTextLengthW(h)) {
        HDC dc=GetDC(h);
        HFONT old=SelectObject(dc,panel.fonts[SEARCH]);
        SetTextColor(dc,panel.ink);
        SetBkMode(dc,TRANSPARENT);
        RECT r; GetClientRect(h,&r);
        r.left=0;
        DrawTextW(dc,panel.clip ? L"Search clipboard history…" : L"Spotlight Search",
                  -1,&r,DT_LEFT|DT_SINGLELINE|DT_NOPREFIX);
        SelectObject(dc,old);
        ReleaseDC(h,dc);
    }
    return ret;
}

static LRESULT CALLBACK panel_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_SHOWWINDOW:
        if (!w && panel.clip && panel.dc) {
            RECT r={0,0,panel.w,panel.h};
            FillRect(panel.dc,&r,panel.bg);
            history_forget();
        }
        break;
    case WM_MOUSEWHEEL:
        if (panel.clip) panel.event=GET_WHEEL_DELTA_WPARAM(w)>0 ? P_UP : P_DOWN;
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(h,&ps);
        if (panel.dc) BitBlt(dc,0,0,panel.w,panel.h,panel.dc,0,0,SRCCOPY);
        EndPaint(h,&ps);
        return 0;
    }
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)w,panel.ink);
        SetBkColor((HDC)w,panel.paper);
        return (LRESULT)panel.bg;
    case WM_SETFOCUS:
        if (panel.edit) SetFocus(panel.edit);
        return 0;
    case WM_COMMAND:
        if ((HWND)l==panel.edit && HIWORD(w)==EN_CHANGE && !panel.setting) {
            panel.changed=true;
            InvalidateRect(panel.edit,NULL,TRUE);
        }
        return 0;
    case WM_DPICHANGED: {
        RECT *r=(RECT *)l;
        SetWindowPos(h,NULL,r->left,r->top,r->right-r->left,r->bottom-r->top,
                     SWP_NOZORDER|SWP_NOACTIVATE);
        panel.redraw=true;
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT pt={(short)LOWORD(l),(short)HIWORD(l)};
        int row=panel_hit(h,pt);
        if (row>=0) panel.event=P_ROW+row;
        else if (PtInRect(&panel.clear,pt)) panel.event=P_CLEAR;
        else SetFocus(panel.edit);
        return 0;
    }
    case WM_CLOSE: hide_spotlight_window_direct(h,true); return 0;
    }
    return DefWindowProcW(h,m,w,l);
}

uint64_t blood_winui_panel_open(void) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HINSTANCE inst=GetModuleHandleW(NULL);
    WNDCLASSW cls={.lpfnWndProc=panel_proc,.hInstance=inst,.hCursor=LoadCursorW(NULL,IDC_ARROW),
                   .lpszClassName=L"BloodLightPanel"};
    if (!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return 0;
    panel.window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST,cls.lpszClassName,L"Spotlight",
        WS_POPUP|WS_CLIPCHILDREN,0,0,680,60,NULL,NULL,inst,NULL);
    if (!panel.window) return 0;
    panel.edit=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,
        0,0,0,0,panel.window,NULL,inst,NULL);
    if (!panel.edit) { blood_winui_panel_close(); return 0; }
    panel.edit_proc=(WNDPROC)SetWindowLongPtrW(panel.edit,GWLP_WNDPROC,(LONG_PTR)panel_edit);
    if (!panel.edit_proc) { blood_winui_panel_close(); return 0; }
    SendMessageW(panel.edit,EM_SETLIMITTEXT,32767,0);
    panel_fonts();
    return (uint64_t)(uintptr_t)panel.window;
}

int32_t blood_winui_panel_next(void) {
    MSG m;
    for (;;) {
        if (panel.changed) { panel.changed=false; return P_QUERY; }
        if (panel.event) { int ev=panel.event; panel.event=0; return ev; }
        if (g_clip_open_requested) return P_CLIP;
        if (g_tray.added && g_tray.ev_tail!=g_tray.ev_head) return P_TRAY;
        if (panel.redraw) { panel.redraw=false; return P_DPI; }
        if (GetMessageW(&m,NULL,0,0)<=0) return 0;
        if (!panel.composing && m.message==WM_KEYDOWN && (m.hwnd==panel.edit || m.hwnd==panel.window)) {
            switch (m.wParam) {
            case VK_UP: return P_UP;
            case VK_DOWN: return P_DOWN;
            case VK_RETURN: return P_ENTER;
            case VK_ESCAPE: return P_ESCAPE;
            }
        }

        TranslateMessage(&m);
        DispatchMessageW(&m);
        if (m.hwnd==panel.window && m.message==PANEL_HOVER_MESSAGE) return P_HOVER;
        if (m.hwnd==panel.window && m.message==WM_NULL) return P_SYNC;
    }
}

uint64_t blood_winui_panel_read(uint8_t *out, size_t cap) {
    wchar_t text[32768];
    int n=GetWindowTextW(panel.edit,text,32768);
    return n ? (uint64_t)WideCharToMultiByte(CP_UTF8,0,text,n,(char *)out,(int)cap,NULL,NULL) : 0;
}

int32_t blood_winui_panel_focus(void) {
    if (panel.window && g_tray.icon && !SendMessageW(panel.window, WM_GETICON, ICON_SMALL, 0)) {
        SendMessageW(panel.window, WM_SETICON, ICON_SMALL, (LPARAM)g_tray.icon);
        SendMessageW(panel.window, WM_SETICON, ICON_BIG, (LPARAM)g_tray.icon);
    }
    if (IsWindowVisible(panel.window)) SetFocus(panel.edit);
    return 0;
}

static void panel_drop_buffer(void) {
    if (panel.dc) DeleteDC(panel.dc);
    if (panel.bitmap) DeleteObject(panel.bitmap);
    panel.dc=NULL;
    panel.bitmap=NULL;
}

int32_t blood_winui_panel_close(void) {
    if (panel.window) DestroyWindow(panel.window);
    history_forget();
    panel_drop_buffer();
    if (panel.bg) DeleteObject(panel.bg);
    for (int i=0;i<FONT_COUNT;i++) if (panel.fonts[i]) DeleteObject(panel.fonts[i]);
    for (size_t i=0;i<128;i++) if (panel.icons[i]) DestroyIcon(panel.icons[i]);
    if (g_shell_com) { CoUninitialize(); g_shell_com=false; }
    memset(&panel,0,sizeof(panel));
    return 0;
}

static void panel_round(RECT r, int radius, COLORREF color) {
    HGDIOBJ pen=SelectObject(panel.dc,GetStockObject(NULL_PEN));
    HGDIOBJ brush=SelectObject(panel.dc,GetStockObject(DC_BRUSH));
    SetDCBrushColor(panel.dc,color);
    RoundRect(panel.dc,r.left,r.top,r.right+1,r.bottom+1,px(radius*2),px(radius*2));
    SelectObject(panel.dc,brush);
    SelectObject(panel.dc,pen);
}

static int panel_text(const wchar_t *s, int font, COLORREF color, RECT r, UINT align) {
    if (!*s || r.right<=r.left) return 0;
    HGDIOBJ old=SelectObject(panel.dc,panel.fonts[font]);
    SetTextColor(panel.dc,color);
    SIZE extent={0};
    GetTextExtentPoint32W(panel.dc,s,(int)wcslen(s),&extent);
    DrawTextW(panel.dc,s,-1,&r,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX|align);
    SelectObject(panel.dc,old);
    return extent.cx;
}

int32_t blood_winui_panel_begin(const uint8_t *query,size_t n,const uint8_t *lens,size_t ln,
                                 uint32_t flags,uint32_t accent) {
    panel_fonts();
    RECT r; GetClientRect(panel.window,&r);
    if (r.right<=0 || r.bottom<=0) return WINUI_ERR_FAILED;
    bool resized=!panel.dc || r.right!=panel.w || r.bottom!=panel.h;
    if (resized) {
        panel_drop_buffer();
        HDC screen=GetDC(panel.window);
        panel.dc=CreateCompatibleDC(screen);
        panel.w=r.right; panel.h=r.bottom;
        panel.bitmap=CreateCompatibleBitmap(screen,panel.w,panel.h);
        ReleaseDC(panel.window,screen);
        if (!panel.dc || !panel.bitmap) { panel_drop_buffer(); return WINUI_ERR_FAILED; }
        SelectObject(panel.dc,panel.bitmap);
        SetBkMode(panel.dc,TRANSPARENT);
    }
    bool dark=flags&1, clip=flags&2, clear=flags&4;
    COLORREF paper=dark?RGB(30,30,30):RGB(246,246,246);
    bool refresh=resized || !panel.bg || panel.paper!=paper || panel.clip!=clip ||
                 clear!=(!IsRectEmpty(&panel.clear));
    if (panel.clip && !clip) history_forget();
    panel.clip=clip;
    if (!panel.bg || panel.paper!=paper) {
        if (panel.bg) DeleteObject(panel.bg);
        panel.bg=CreateSolidBrush(paper);
        panel.paper=paper;
    }
    panel.ink=dark?RGB(245,245,247):RGB(29,29,31);
    panel.muted=dark?RGB(152,152,157):RGB(110,110,115);
    panel.accent=RGB((accent>>16)&255,(accent>>8)&255,accent&255);
    FillRect(panel.dc,&r,panel.bg);
    wchar_t glyph[8];
    utf8_to_wide_buf(lens,ln,glyph,8);
    panel_text(glyph,LENS,clip?panel.accent:panel.muted,(RECT){px(20),0,px(44),px(60)},DT_CENTER);
    SetRectEmpty(&panel.clear);
    if (clear) {
        panel.clear=(RECT){r.right-px(68),px(18),r.right-px(20),px(42)};
        panel_round(panel.clear,6,mix_color(paper,panel.ink,8));
        panel_text(L"Clear",CAPTION,panel.muted,panel.clear,DT_CENTER);
    }
    if (flags&8) {
        RECT line={0,px(60),r.right,px(61)};
        SetDCBrushColor(panel.dc,mix_color(paper,dark?RGB(255,255,255):0,dark?10:9));
        FillRect(panel.dc,&line,GetStockObject(DC_BRUSH));
    }
    if (refresh) {
        HGDIOBJ old=SelectObject(panel.dc,panel.fonts[SEARCH]);
        TEXTMETRICW tm;
        GetTextMetricsW(panel.dc,&tm);
        SelectObject(panel.dc,old);
        MoveWindow(panel.edit,px(56),(px(60)-tm.tmHeight)/2,r.right-px(clear?136:76),tm.tmHeight+2,FALSE);
        SendMessageW(panel.edit,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,0);
        InvalidateRect(panel.edit,NULL,TRUE);
    }
    wchar_t desired[32768], current[32768];
    utf8_to_wide_buf(query,n,desired,32768);
    GetWindowTextW(panel.edit,current,32768);
    if (wcscmp(desired,current)) {
        panel.setting=true;
        SetWindowTextW(panel.edit,desired);
        SendMessageW(panel.edit,EM_SETSEL,(WPARAM)-1,-1);
        panel.setting=false;
    }
    panel.rows=0;
    return 0;
}

int32_t blood_winui_panel_icon(uint32_t id, const uint8_t *pixels, size_t len) {
    if (!id || id>128 || len!=48*48*4) return WINUI_ERR_INVALID_ARG;
    HICON icon=rgba_to_hicon(pixels,48,48);
    if (!icon) return WINUI_ERR_FAILED;
    if (panel.icons[id-1]) DestroyIcon(panel.icons[id-1]);
    panel.icons[id-1]=icon;
    return WINUI_OK;
}

int32_t blood_winui_panel_row(int32_t top,uint32_t flags,const uint8_t *title,size_t tn,
                              const uint8_t *sub,size_t sn,const uint8_t *glyph,size_t gn,
                              uint32_t id) {
    if (!panel.dc || panel.rows>=8) return WINUI_ERR_INVALID_ARG;
    bool selected=flags&1, calc=flags&2;
    RECT r={px(8),px(top),panel.w-px(8),px(top+(calc?60:44))};
    panel.hit[panel.rows++]=r;
    COLORREF bg=selected?mix_color(panel.paper,panel.accent,92):panel.paper;
    COLORREF fg=selected?RGB(255,255,255):panel.ink;
    COLORREF secondary=selected?mix_color(bg,fg,76):panel.muted;
    if (selected) panel_round(r,8,bg);
    wchar_t name[32768],detail[32768],symbol[8];
    utf8_to_wide_buf(title,tn,name,32768);
    utf8_to_wide_buf(sub,sn,detail,32768);
    utf8_to_wide_buf(glyph,gn,symbol,8);
    HICON icon=id && id<=128 ? panel.icons[id-1] : NULL;
    if (icon) {
        DrawIconEx(panel.dc,px(20),(r.top+r.bottom-px(26))/2,icon,px(26),px(26),0,NULL,DI_NORMAL);
    } else panel_text(symbol,GLYPH,selected?fg:secondary,(RECT){px(20),r.top,px(46),r.bottom},DT_CENTER);
    r.left=px(58); r.right-=px(12);
    if (selected) {
        panel_text(L"↵",CAPTION,mix_color(bg,fg,80),r,DT_RIGHT);
        r.right-=px(24);
    }
    if (calc) {
        r.right-=panel_text(detail,VALUE,fg,r,DT_RIGHT)+px(10);
        panel_text(name,CAPTION,secondary,r,DT_LEFT);
    } else {
        r.left+=panel_text(name,TITLE,fg,r,DT_LEFT)+px(8);
        panel_text(detail,CAPTION,secondary,r,DT_LEFT);
    }
    return 0;
}

int32_t blood_winui_panel_present(void) {
    RedrawWindow(panel.window,NULL,NULL,RDW_INVALIDATE|RDW_UPDATENOW|RDW_NOCHILDREN);
    UpdateWindow(panel.edit);
    return 0;
}
