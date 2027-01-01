// Native Win32 / DWM / Shell implementation for BloodLight (Spotlight for Windows).
// Zero external DLL dependencies; compiles cleanly with Clang -std=c23 on Windows x86-64.
#include "winui_abi.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <dwmapi.h>
#include <objbase.h>
#include <psapi.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif
#ifndef NIN_BALLOONUSERCLICK
#define NIN_BALLOONUSERCLICK (WM_USER + 5)
#endif

#define WINUI_WM_TRAY       (WM_APP + 0x51)
#define WINUI_TRAY_ICON_ID  1u
#define WINUI_EVENT_CAP     64u
#define WINUI_MAX_MENU_SPEC 16384u
#define WINUI_MAX_ICON_DIM  256u

typedef struct {
    uint32_t kind;
    uint32_t item_id;
} WinuiTrayEvent;

typedef struct {
    HWND            hwnd;
    UINT            taskbar_created_msg;
    HICON           icon;
    NOTIFYICONDATAW nid;
    bool            added;
    char           *menu_spec;
    size_t          menu_spec_len;
    WinuiTrayEvent  events[WINUI_EVENT_CAP];
    uint32_t        ev_head;
    uint32_t        ev_tail;
} WinuiTrayState;

static WinuiTrayState g_tray = {0};

static void tray_push_event(uint32_t kind, uint32_t item_id) {
    uint32_t next = (g_tray.ev_head + 1u) % WINUI_EVENT_CAP;
    if (next == g_tray.ev_tail) {
        g_tray.ev_tail = (g_tray.ev_tail + 1u) % WINUI_EVENT_CAP;
    }
    g_tray.events[g_tray.ev_head].kind = kind;
    g_tray.events[g_tray.ev_head].item_id = item_id;
    g_tray.ev_head = next;
}

static size_t utf8_to_wide_buf(const uint8_t *src, size_t src_len, wchar_t *dst, size_t dst_cap) {
    if (!dst || dst_cap == 0u) return 0u;
    dst[0] = L'\0';
    if (!src || src_len == 0u) return 0u;
    int needed = MultiByteToWideChar(CP_UTF8, 0, (const char *)src, (int)src_len, dst, (int)(dst_cap - 1u));
    if (needed <= 0) {
        dst[0] = L'\0';
        return 0u;
    }
    dst[needed] = L'\0';
    return (size_t)needed;
}

static HICON rgba_to_hicon(const uint8_t *rgba, uint32_t width, uint32_t height) {
    if (!rgba || width == 0u || height == 0u || width > WINUI_MAX_ICON_DIM || height > WINUI_MAX_ICON_DIM) {
        return NULL;
    }
    BITMAPV5HEADER bi;
    memset(&bi, 0, sizeof(bi));
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = (LONG)width;
    bi.bV5Height = -(LONG)height; // top-down
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000u;
    bi.bV5GreenMask = 0x0000FF00u;
    bi.bV5BlueMask = 0x000000FFu;
    bi.bV5AlphaMask = 0xFF000000u;

    void *bits = NULL;
    HDC hdc = GetDC(NULL);
    HBITMAP color_bmp = CreateDIBSection(hdc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, hdc);
    if (!color_bmp || !bits) {
        if (color_bmp) DeleteObject(color_bmp);
        return NULL;
    }

    uint8_t *dst = (uint8_t *)bits;
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; i++) {
        uint32_t r = rgba[i * 4u + 0u];
        uint32_t g = rgba[i * 4u + 1u];
        uint32_t b = rgba[i * 4u + 2u];
        uint32_t a = rgba[i * 4u + 3u];
        // Premultiplied BGRA for crisp alpha blending on Windows taskbar.
        dst[i * 4u + 0u] = (uint8_t)((b * a + 127u) / 255u);
        dst[i * 4u + 1u] = (uint8_t)((g * a + 127u) / 255u);
        dst[i * 4u + 2u] = (uint8_t)((r * a + 127u) / 255u);
        dst[i * 4u + 3u] = (uint8_t)a;
    }

    HBITMAP mask_bmp = CreateBitmap((int)width, (int)height, 1, 1, NULL);
    ICONINFO ii;
    memset(&ii, 0, sizeof(ii));
    ii.fIcon = TRUE;
    ii.hbmMask = mask_bmp;
    ii.hbmColor = color_bmp;

    HICON icon = CreateIconIndirect(&ii);
    if (mask_bmp) DeleteObject(mask_bmp);
    DeleteObject(color_bmp);
    return icon;
}

static void show_tray_context_menu(HWND hwnd) {
    if (!g_tray.menu_spec || g_tray.menu_spec_len == 0u) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    const char *p = g_tray.menu_spec;
    const char *end = p + g_tray.menu_spec_len;
    UINT item_count = 0u;

    while (p < end) {
        const char *nl = (const char *)memchr(p, '\n', (size_t)(end - p));
        const char *line_end = nl ? nl : end;
        size_t line_len = (size_t)(line_end - p);
        if (line_len > 0u && p[line_len - 1u] == '\r') line_len--;

        if (line_len > 0u) {
            const char *t1 = (const char *)memchr(p, '\t', line_len);
            if (t1) {
                const char *rest = t1 + 1;
                size_t rest_len = line_len - (size_t)(rest - p);
                const char *t2 = (const char *)memchr(rest, '\t', rest_len);
                if (t2) {
                    char num_buf[32];
                    size_t id_len = (size_t)(t1 - p);
                    if (id_len >= sizeof(num_buf)) id_len = sizeof(num_buf) - 1u;
                    memcpy(num_buf, p, id_len);
                    num_buf[id_len] = '\0';
                    uint32_t id = (uint32_t)strtoul(num_buf, NULL, 10);

                    size_t fl_len = (size_t)(t2 - rest);
                    if (fl_len >= sizeof(num_buf)) fl_len = sizeof(num_buf) - 1u;
                    memcpy(num_buf, rest, fl_len);
                    num_buf[fl_len] = '\0';
                    uint32_t flags = (uint32_t)strtoul(num_buf, NULL, 10);

                    const uint8_t *label = (const uint8_t *)(t2 + 1);
                    size_t label_len = line_len - (size_t)((t2 + 1) - p);

                    if ((flags & WINUI_MENU_SEPARATOR) != 0u) {
                        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
                    } else {
                        wchar_t wlabel[256];
                        utf8_to_wide_buf(label, label_len, wlabel, 256u);
                        UINT mf = MF_STRING;
                        if ((flags & WINUI_MENU_CHECKED) != 0u) mf |= MF_CHECKED;
                        if ((flags & WINUI_MENU_DISABLED) != 0u) mf |= MF_GRAYED;
                        AppendMenuW(menu, mf, (UINT_PTR)id, wlabel);
                    }
                    item_count++;
                }
            }
        }
        p = nl ? (nl + 1) : end;
    }

    if (item_count > 0u) {
        POINT pt;
        GetCursorPos(&pt);
        SetForegroundWindow(hwnd);
        UINT cmd = (UINT)TrackPopupMenuEx(
            menu,
            TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY | TPM_BOTTOMALIGN,
            pt.x,
            pt.y,
            hwnd,
            NULL
        );
        PostMessageW(hwnd, WM_NULL, 0, 0);
        if (cmd != 0u) {
            tray_push_event(WINUI_TRAY_MENU_ITEM, cmd);
        }
    }
    DestroyMenu(menu);
}

static LRESULT CALLBACK tray_wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (g_tray.taskbar_created_msg != 0u && msg == g_tray.taskbar_created_msg) {
        if (g_tray.added) {
            if (Shell_NotifyIconW(NIM_ADD, &g_tray.nid)) {
                tray_push_event(WINUI_TRAY_READDED, 0u);
            }
        }
        return 0;
    }
    if (msg == WM_HOTKEY) {
        tray_push_event(WINUI_TRAY_HOTKEY, (uint32_t)wparam);
        return 0;
    }
    if (msg == WINUI_WM_TRAY) {
        UINT ev = (UINT)(lparam & 0xFFFFu);
        switch (ev) {
            case WM_LBUTTONUP:
                tray_push_event(WINUI_TRAY_LEFT_CLICK, 0u);
                break;
            case WM_LBUTTONDBLCLK:
                tray_push_event(WINUI_TRAY_DOUBLE_CLICK, 0u);
                break;
            case WM_RBUTTONUP:
                tray_push_event(WINUI_TRAY_RIGHT_CLICK, 0u);
                show_tray_context_menu(hwnd);
                break;
            case NIN_BALLOONUSERCLICK:
                tray_push_event(WINUI_TRAY_BALLOON, 0u);
                break;
            default:
                break;
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static bool ensure_tray_window(void) {
    if (g_tray.hwnd) return true;
    static bool registered = false;
    const wchar_t *cls_name = L"BloodWinUiTrayWindow";
    HINSTANCE hinst = GetModuleHandleW(NULL);
    if (!registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = tray_wndproc;
        wc.hInstance = hinst;
        wc.lpszClassName = cls_name;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
        registered = true;
    }
    // Top-level hidden window (not HWND_MESSAGE) so we receive Explorer's TaskbarCreated broadcast.
    HWND hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW,
        cls_name,
        L"",
        WS_POPUP,
        0, 0, 0, 0,
        NULL, NULL, hinst, NULL
    );
    if (!hwnd) return false;
    g_tray.hwnd = hwnd;
    g_tray.taskbar_created_msg = RegisterWindowMessageW(L"TaskbarCreated");
    return true;
}

int32_t blood_winui_tray_set_icon(const uint8_t *rgba, size_t rgba_len, uint32_t width, uint32_t height,
                                  const uint8_t *tooltip, size_t tooltip_len) {
    if (!rgba || width == 0u || height == 0u || width > WINUI_MAX_ICON_DIM || height > WINUI_MAX_ICON_DIM) {
        return WINUI_ERR_INVALID_ARG;
    }
    size_t expected = (size_t)width * (size_t)height * 4u;
    if (rgba_len < expected) return WINUI_ERR_INVALID_ARG;
    if (!ensure_tray_window()) return WINUI_ERR_FAILED;

    HICON new_icon = rgba_to_hicon(rgba, width, height);
    if (!new_icon) return WINUI_ERR_FAILED;

    g_tray.nid.cbSize = sizeof(NOTIFYICONDATAW);
    g_tray.nid.hWnd = g_tray.hwnd;
    g_tray.nid.uID = WINUI_TRAY_ICON_ID;
    g_tray.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_tray.nid.uCallbackMessage = WINUI_WM_TRAY;
    g_tray.nid.hIcon = new_icon;
    utf8_to_wide_buf(tooltip, tooltip_len, g_tray.nid.szTip, 128u);

    DWORD op = g_tray.added ? NIM_MODIFY : NIM_ADD;
    BOOL ok = Shell_NotifyIconW(op, &g_tray.nid);
    if (!ok && g_tray.added) {
        ok = Shell_NotifyIconW(NIM_ADD, &g_tray.nid);
    }
    if (!ok) {
        DestroyIcon(new_icon);
        return WINUI_ERR_FAILED;
    }

    if (g_tray.icon) DestroyIcon(g_tray.icon);
    g_tray.icon = new_icon;
    g_tray.added = true;
    return WINUI_OK;
}

int32_t blood_winui_tray_set_tooltip(const uint8_t *tooltip, size_t tooltip_len) {
    if (!g_tray.added) return WINUI_ERR_NOT_FOUND;
    g_tray.nid.uFlags = NIF_TIP;
    utf8_to_wide_buf(tooltip, tooltip_len, g_tray.nid.szTip, 128u);
    return Shell_NotifyIconW(NIM_MODIFY, &g_tray.nid) ? WINUI_OK : WINUI_ERR_FAILED;
}

int32_t blood_winui_tray_set_menu(const uint8_t *spec_utf8, size_t spec_len) {
    if (spec_len > WINUI_MAX_MENU_SPEC) return WINUI_ERR_INVALID_ARG;
    free(g_tray.menu_spec);
    g_tray.menu_spec = NULL;
    g_tray.menu_spec_len = 0u;
    if (!spec_utf8 || spec_len == 0u) return WINUI_OK;
    char *copy = (char *)malloc(spec_len + 1u);
    if (!copy) return WINUI_ERR_FAILED;
    memcpy(copy, spec_utf8, spec_len);
    copy[spec_len] = '\0';
    g_tray.menu_spec = copy;
    g_tray.menu_spec_len = spec_len;
    return WINUI_OK;
}

int32_t blood_winui_tray_notify(const uint8_t *title, size_t title_len,
                                const uint8_t *body, size_t body_len, uint32_t kind) {
    if (!g_tray.added) return WINUI_ERR_NOT_FOUND;
    g_tray.nid.uFlags = NIF_INFO;
    utf8_to_wide_buf(title, title_len, g_tray.nid.szInfoTitle, 64u);
    utf8_to_wide_buf(body, body_len, g_tray.nid.szInfo, 256u);
    DWORD info_flags = NIIF_INFO;
    if (kind == 1u) info_flags = NIIF_WARNING;
    else if (kind == 2u) info_flags = NIIF_ERROR;
    else if (kind == 3u) info_flags = NIIF_NONE;
    g_tray.nid.dwInfoFlags = info_flags;
    return Shell_NotifyIconW(NIM_MODIFY, &g_tray.nid) ? WINUI_OK : WINUI_ERR_FAILED;
}

static uint64_t g_last_auto_hide_ms = 0u;

int32_t blood_winui_tray_poll(uint32_t *out_kind, uint32_t *out_item_id) {
    if (!out_kind || !out_item_id) return WINUI_ERR_INVALID_ARG;
    *out_kind = WINUI_TRAY_NONE;
    *out_item_id = 0u;
    if (g_tray.hwnd) {
        MSG msg;
        while (PeekMessageW(&msg, g_tray.hwnd, 0u, 0u, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (g_tray.ev_tail == g_tray.ev_head) return WINUI_EMPTY;
    WinuiTrayEvent ev = g_tray.events[g_tray.ev_tail];
    g_tray.ev_tail = (g_tray.ev_tail + 1u) % WINUI_EVENT_CAP;
    // If clicking the tray icon just auto-dismissed Spotlight via WA_INACTIVE, don't bounce it back open.
    if (ev.kind == WINUI_TRAY_LEFT_CLICK && g_last_auto_hide_ms != 0u) {
        uint64_t elapsed = GetTickCount64() - g_last_auto_hide_ms;
        g_last_auto_hide_ms = 0u;
        if (elapsed < 350u) return WINUI_EMPTY;
    }
    *out_kind = ev.kind;
    *out_item_id = ev.item_id;
    return WINUI_OK;
}

int32_t blood_winui_tray_register_hotkey(uint32_t id, uint32_t vk, uint32_t mods) {
    if (id == 0u || id > 0xBFFFu) return WINUI_ERR_INVALID_ARG;
    if (!ensure_tray_window()) return WINUI_ERR_FAILED;
    (void)UnregisterHotKey(g_tray.hwnd, (int)id);
    // mods: bit0=Alt, bit1=Ctrl, bit2=Shift, bit3=Win
    UINT fs = MOD_NOREPEAT;
    if ((mods & 1u) != 0u) fs |= MOD_ALT;
    if ((mods & 2u) != 0u) fs |= MOD_CONTROL;
    if ((mods & 4u) != 0u) fs |= MOD_SHIFT;
    if ((mods & 8u) != 0u) fs |= MOD_WIN;
    return RegisterHotKey(g_tray.hwnd, (int)id, fs, (UINT)vk) ? WINUI_OK : WINUI_ERR_FAILED;
}

int32_t blood_winui_tray_remove(void) {
    if (g_tray.hwnd) {
        (void)UnregisterHotKey(g_tray.hwnd, 1);
    }
    if (g_tray.added) {
        Shell_NotifyIconW(NIM_DELETE, &g_tray.nid);
        g_tray.added = false;
    }
    if (g_tray.icon) {
        DestroyIcon(g_tray.icon);
        g_tray.icon = NULL;
    }
    free(g_tray.menu_spec);
    g_tray.menu_spec = NULL;
    g_tray.menu_spec_len = 0u;
    if (g_tray.hwnd) {
        DestroyWindow(g_tray.hwnd);
        g_tray.hwnd = NULL;
    }
    g_tray.ev_head = 0u;
    g_tray.ev_tail = 0u;
    return WINUI_OK;
}

typedef struct {
    DWORD target_pid;
    HWND  found;
    HWND  hidden_fallback;
} FindWinCtx;

static HWND     g_cursor_hwnd = NULL;

static BOOL CALLBACK find_proc_window_cb(HWND hwnd, LPARAM lp) {
    FindWinCtx *ctx = (FindWinCtx *)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->target_pid) return TRUE;
    if (hwnd == g_tray.hwnd) return TRUE;
    if (!IsWindowVisible(hwnd)) {
        if (!ctx->hidden_fallback) ctx->hidden_fallback = hwnd;
        return TRUE;
    }
    ctx->found = hwnd;
    return FALSE;
}

static HWND resolve_target_hwnd(uint64_t raw_hwnd) {
    if (raw_hwnd != 0u) {
        HWND h = (HWND)(uintptr_t)raw_hwnd;
        if (IsWindow(h)) return h;
    }
    if (g_cursor_hwnd && IsWindow(g_cursor_hwnd)) return g_cursor_hwnd;
    HWND fg = GetForegroundWindow();
    if (fg) {
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        if (pid == GetCurrentProcessId() && fg != g_tray.hwnd) return fg;
    }
    FindWinCtx ctx = { .target_pid = GetCurrentProcessId(), .found = NULL, .hidden_fallback = NULL };
    EnumWindows(find_proc_window_cb, (LPARAM)&ctx);
    return ctx.found ? ctx.found : ctx.hidden_fallback;
}

int32_t blood_winui_chrome_set_dark_mode(uint64_t raw_hwnd, uint32_t dark) {
    HWND hwnd = resolve_target_hwnd(raw_hwnd);
    if (!hwnd) return WINUI_ERR_NOT_FOUND;
    BOOL val = dark ? TRUE : FALSE;
    HRESULT hr = DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &val, sizeof(val));
    return SUCCEEDED(hr) ? WINUI_OK : WINUI_ERR_FAILED;
}

int32_t blood_winui_chrome_set_backdrop(uint64_t raw_hwnd, uint32_t backdrop) {
    HWND hwnd = resolve_target_hwnd(raw_hwnd);
    if (!hwnd) return WINUI_ERR_NOT_FOUND;
    if (backdrop > WINUI_BACKDROP_MICA_ALT) return WINUI_ERR_INVALID_ARG;
    int val = (int)backdrop;
    HRESULT hr = DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &val, sizeof(val));
    return SUCCEEDED(hr) ? WINUI_OK : WINUI_ERR_FAILED;
}

int32_t blood_winui_chrome_set_corners(uint64_t raw_hwnd, uint32_t corner_pref) {
    HWND hwnd = resolve_target_hwnd(raw_hwnd);
    if (!hwnd) return WINUI_ERR_NOT_FOUND;
    if (corner_pref > WINUI_CORNER_ROUND_SM) return WINUI_ERR_INVALID_ARG;
    int val = (int)corner_pref;
    HRESULT hr = DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &val, sizeof(val));
    return SUCCEEDED(hr) ? WINUI_OK : WINUI_ERR_FAILED;
}

static WNDPROC  g_cursor_orig_proc = NULL;
static HCURSOR  g_active_cursor = NULL;
static uint32_t g_active_cursor_kind = 0u;
static bool     g_use_cursor_zones = false;
static int32_t  g_zone_search_h_pt = 60;
static int32_t  g_zone_list_top_pt = 68;
static int32_t  g_zone_row_h_pt = 44;
static uint32_t g_zone_row_count = 0u;
static int32_t  g_hovered_row = -1;
static bool     g_tracking_leave = false;
static uint32_t g_panel_hk_id = 0u;
static uint32_t g_clip_hk_id = 0u;
static bool     g_clip_listener_added = false;
static bool     g_clip_open_requested = false;
static int32_t  g_panel_hk_w = 680;
static int32_t  g_panel_hk_h = 60;
static bool     g_just_shown = false;
static bool     g_suppress_deactivate = false;
static uint64_t g_last_show_ms = 0u;
static HWND     g_prev_fg_hwnd = NULL;

static void clip_capture_current(void);

static int32_t hovered_row_for_point(HWND hwnd, POINT pt) {
    if (!g_use_cursor_zones || g_zone_row_count == 0u) return -1;
    UINT dpi = GetDpiForWindow(hwnd);
    if (dpi < 96u) dpi = 96u;
    int32_t lt = MulDiv(g_zone_list_top_pt, (int)dpi, 96);
    int32_t rh = MulDiv(g_zone_row_h_pt, (int)dpi, 96);
    if (rh <= 0 || pt.y < lt) return -1;
    int32_t idx = (pt.y - lt) / rh;
    if (idx < 0 || idx >= (int32_t)g_zone_row_count) return -1;
    return idx;
}

static HCURSOR load_cursor_for_kind(uint32_t kind) {
    switch (kind) {
        case 1u:  return LoadCursorW(NULL, IDC_HAND);
        case 2u:  return LoadCursorW(NULL, IDC_IBEAM);
        case 3u:  return LoadCursorW(NULL, IDC_SIZEWE);
        case 4u:  return LoadCursorW(NULL, IDC_SIZENS);
        default:  return LoadCursorW(NULL, IDC_ARROW);
    }
}

static HCURSOR cursor_for_client_point(HWND hwnd, POINT pt) {
    if (!g_use_cursor_zones) {
        return g_active_cursor ? g_active_cursor : LoadCursorW(NULL, IDC_ARROW);
    }
    UINT dpi = GetDpiForWindow(hwnd);
    if (dpi < 96u) dpi = 96u;
    int32_t sh = MulDiv(g_zone_search_h_pt, (int)dpi, 96);
    int32_t lt = MulDiv(g_zone_list_top_pt, (int)dpi, 96);
    int32_t rh = MulDiv(g_zone_row_h_pt, (int)dpi, 96);
    int32_t lb = lt + rh * (int32_t)g_zone_row_count;
    int32_t icon_x_end = MulDiv(56, (int)dpi, 96);
    if (pt.y >= 0 && pt.y < sh && pt.x >= icon_x_end) {
        return LoadCursorW(NULL, IDC_IBEAM);
    }
    if (g_zone_row_count > 0u && pt.y >= lt && pt.y < lb) {
        return LoadCursorW(NULL, IDC_HAND);
    }
    return LoadCursorW(NULL, IDC_ARROW);
}

static void hide_spotlight_window_direct(HWND hwnd, bool restore_prev_fg) {
    if (!hwnd) return;
    bool was_fg = (GetForegroundWindow() == hwnd);
    g_suppress_deactivate = true;
    ShowWindow(hwnd, SW_HIDE);
    g_hovered_row = -1;
    g_tracking_leave = false;
    g_just_shown = false;
    if (restore_prev_fg && was_fg && g_prev_fg_hwnd && IsWindow(g_prev_fg_hwnd) && g_prev_fg_hwnd != hwnd) {
        SetForegroundWindow(g_prev_fg_hwnd);
    }
    g_prev_fg_hwnd = NULL;
    g_suppress_deactivate = false;
    (void)EmptyWorkingSet(GetCurrentProcess());
    PostMessageW(hwnd, WM_NULL, 0, 0);
}

static void toggle_spotlight_window_direct(HWND hwnd) {
    if (IsWindowVisible(hwnd)) {
        hide_spotlight_window_direct(hwnd, true);
    } else {
        HWND cur_fg = GetForegroundWindow();
        if (cur_fg && cur_fg != hwnd && cur_fg != g_tray.hwnd) {
            g_prev_fg_hwnd = cur_fg;
        }
        g_suppress_deactivate = true;
        POINT pt = {0, 0};
        GetCursorPos(&pt);
        HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi;
        memset(&mi, 0, sizeof(mi));
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(mon, &mi)) {
            RECT wr;
            GetWindowRect(hwnd, &wr);
            int32_t w = wr.right - wr.left;
            int32_t h = wr.bottom - wr.top;
            if (w <= 0) w = g_panel_hk_w;
            if (h <= 0) h = g_panel_hk_h;
            int32_t mw = mi.rcWork.right - mi.rcWork.left;
            int32_t mh = mi.rcWork.bottom - mi.rcWork.top;
            int32_t x = mi.rcWork.left + (mw - w) / 2;
            int32_t y = mi.rcWork.top + (mh * 20) / 100;
            SetWindowPos(hwnd, HWND_TOPMOST, x, y, w, h, SWP_SHOWWINDOW);
        } else {
            ShowWindow(hwnd, SW_SHOW);
        }
        g_hovered_row = -1;
        g_tracking_leave = false;
        g_just_shown = true;
        g_last_show_ms = GetTickCount64();
        BringWindowToTop(hwnd);
        SetForegroundWindow(hwnd);
        SetFocus(hwnd);
        g_suppress_deactivate = false;
        // Wake the Blood event loop immediately so state.visible & focus stay 100% synced.
        PostMessageW(hwnd, WM_NULL, 0, 0);
    }
}

static void update_hovered_row(HWND hwnd, int32_t next_row) {
    if (next_row != g_hovered_row) {
        g_hovered_row = next_row;
        PostMessageW(hwnd, WM_NULL, 0, 0);
    }
}

static LRESULT CALLBACK cursor_subclass_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEMOVE && g_use_cursor_zones) {
        if (!g_tracking_leave) {
            TRACKMOUSEEVENT tme;
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            tme.dwHoverTime = 0u;
            if (TrackMouseEvent(&tme)) g_tracking_leave = true;
        }
        POINT pt = { (LONG)(short)LOWORD(lp), (LONG)(short)HIWORD(lp) };
        update_hovered_row(hwnd, hovered_row_for_point(hwnd, pt));
    }
    if (msg == WM_MOUSELEAVE) {
        g_tracking_leave = false;
        update_hovered_row(hwnd, -1);
    }
    if (msg == WM_SETCURSOR && LOWORD(lp) == HTCLIENT) {
        if (g_use_cursor_zones) {
            POINT pt;
            if (GetCursorPos(&pt) && ScreenToClient(hwnd, &pt)) {
                update_hovered_row(hwnd, hovered_row_for_point(hwnd, pt));
                SetCursor(cursor_for_client_point(hwnd, pt));
                return TRUE;
            }
        } else if (g_active_cursor) {
            SetCursor(g_active_cursor);
            return TRUE;
        }
    }
    if (msg == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE && g_use_cursor_zones && !g_suppress_deactivate) {
        // Match macOS Spotlight: clicking outside, Alt+Tab, or switching apps dismisses immediately.
        // Ignore transient WA_INACTIVE emitted during the first 120ms of Alt+Space show transition.
        if (IsWindowVisible(hwnd) && (GetTickCount64() - g_last_show_ms) >= 120u) {
            g_last_auto_hide_ms = GetTickCount64();
            hide_spotlight_window_direct(hwnd, false);
        }
    }
    if (msg == WM_CLIPBOARDUPDATE) {
        clip_capture_current();
        return 0;
    }
    if (msg == WM_HOTKEY && g_panel_hk_id != 0u && (uint32_t)wp == g_panel_hk_id) {
        toggle_spotlight_window_direct(hwnd);
        // Also forward a hotkey event to the Blood tray ring so visibility/focus sync instantly.
        tray_push_event(WINUI_TRAY_HOTKEY, g_panel_hk_id);
        return 0;
    }
    if (msg == WM_HOTKEY && g_clip_hk_id != 0u && (uint32_t)wp == g_clip_hk_id) {
        g_clip_open_requested = true;
        if (!IsWindowVisible(hwnd)) {
            toggle_spotlight_window_direct(hwnd);
        } else {
            g_just_shown = true;
            g_last_show_ms = GetTickCount64();
            BringWindowToTop(hwnd);
            SetForegroundWindow(hwnd);
            SetFocus(hwnd);
            PostMessageW(hwnd, WM_NULL, 0, 0);
        }
        return 0;
    }
    if (msg == WM_NCDESTROY && g_cursor_orig_proc) {
        WNDPROC orig = g_cursor_orig_proc;
        if (g_clip_listener_added) {
            (void)RemoveClipboardFormatListener(hwnd);
            g_clip_listener_added = false;
        }
        if (g_clip_hk_id != 0u) {
            (void)UnregisterHotKey(hwnd, (int)g_clip_hk_id);
            g_clip_hk_id = 0u;
        }
        if (g_panel_hk_id != 0u) {
            (void)UnregisterHotKey(hwnd, (int)g_panel_hk_id);
            g_panel_hk_id = 0u;
        }
        g_cursor_hwnd = NULL;
        g_cursor_orig_proc = NULL;
        SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)orig);
        return CallWindowProcW(orig, hwnd, msg, wp, lp);
    }
    return CallWindowProcW(g_cursor_orig_proc, hwnd, msg, wp, lp);
}

static void ensure_panel_subclass(HWND hwnd) {
    if (!hwnd || g_cursor_hwnd == hwnd) return;
    if (g_cursor_hwnd && g_cursor_orig_proc && IsWindow(g_cursor_hwnd)) {
        if (g_clip_listener_added) {
            (void)RemoveClipboardFormatListener(g_cursor_hwnd);
            g_clip_listener_added = false;
        }
        SetWindowLongPtrW(g_cursor_hwnd, GWLP_WNDPROC, (LONG_PTR)g_cursor_orig_proc);
    }
    g_cursor_orig_proc = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)cursor_subclass_proc);
    g_cursor_hwnd = g_cursor_orig_proc ? hwnd : NULL;
    if (g_cursor_hwnd && !g_clip_listener_added) {
        if (AddClipboardFormatListener(g_cursor_hwnd)) {
            g_clip_listener_added = true;
            clip_capture_current();
        }
    }
}

int32_t blood_winui_chrome_set_cursor(uint64_t raw_hwnd, uint32_t cursor_kind) {
    HWND hwnd = resolve_target_hwnd(raw_hwnd);
    if (!hwnd) return WINUI_ERR_NOT_FOUND;
    if (cursor_kind > 4u) return WINUI_ERR_INVALID_ARG;
    g_use_cursor_zones = false;
    ensure_panel_subclass(hwnd);
    if (g_active_cursor_kind != cursor_kind || !g_active_cursor) {
        g_active_cursor_kind = cursor_kind;
        g_active_cursor = load_cursor_for_kind(cursor_kind);
    }
    if (g_active_cursor) {
        POINT pt;
        if (GetCursorPos(&pt) && WindowFromPoint(pt) == hwnd) {
            SetCursor(g_active_cursor);
        }
    }
    return WINUI_OK;
}

int32_t blood_winui_chrome_set_topmost(uint64_t raw_hwnd, uint32_t topmost) {
    HWND hwnd = resolve_target_hwnd(raw_hwnd);
    if (!hwnd) return WINUI_ERR_NOT_FOUND;
    HWND after = topmost ? HWND_TOPMOST : HWND_NOTOPMOST;
    BOOL ok = SetWindowPos(hwnd, after, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    return ok ? WINUI_OK : WINUI_ERR_FAILED;
}

int32_t blood_winui_chrome_system_is_dark(uint32_t *out_dark) {
    if (!out_dark) return WINUI_ERR_INVALID_ARG;
    *out_dark = 1u;
    DWORD val = 0;
    DWORD sz = sizeof(val);
    LONG rc = RegGetValueW(
        HKEY_CURRENT_USER,
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",
        RRF_RT_REG_DWORD,
        NULL,
        &val,
        &sz
    );
    if (rc != ERROR_SUCCESS) return WINUI_ERR_NOT_FOUND;
    *out_dark = (val == 0) ? 1u : 0u;
    return WINUI_OK;
}

int32_t blood_winui_chrome_accent_rgb(uint32_t *out_rgb) {
    if (!out_rgb) return WINUI_ERR_INVALID_ARG;
    *out_rgb = 0x60CDFFu;
    DWORD abgr = 0;
    DWORD sz = sizeof(abgr);
    LONG rc = RegGetValueW(
        HKEY_CURRENT_USER,
        L"SOFTWARE\\Microsoft\\Windows\\DWM",
        L"AccentColor",
        RRF_RT_REG_DWORD,
        NULL,
        &abgr,
        &sz
    );
    if (rc != ERROR_SUCCESS) return WINUI_ERR_NOT_FOUND;
    // Windows stores AccentColor as 0xAABBGGRR; convert to 0xRRGGBB.
    uint32_t r = abgr & 0xFFu;
    uint32_t g = (abgr >> 8) & 0xFFu;
    uint32_t b = (abgr >> 16) & 0xFFu;
    *out_rgb = (r << 16) | (g << 8) | b;
    return WINUI_OK;
}

// Zero-polling macOS-style clipboard history ring (up to 50 entries, 16 KB UTF-8 max each).
#define CLIP_HIST_CAP 50u
#define CLIP_ENTRY_MAX_BYTES 16384u
#define CLIP_PREVIEW_MAX_BYTES 140u

typedef struct {
    uint32_t id;
    char    *text;
    size_t   len;
    size_t   chars;
    uint64_t ts_ms;
} ClipHistItem;

static ClipHistItem g_clip_hist[CLIP_HIST_CAP];
static uint32_t     g_clip_hist_count = 0u;
static uint32_t     g_clip_next_id = 1u;
static bool         g_ignore_next_clipboard = false;

static size_t utf8_char_count(const char *s, size_t n) {
    size_t c = 0u;
    for (size_t i = 0u; i < n; i++) {
        if (((unsigned char)s[i] & 0xC0u) != 0x80u) c++;
    }
    return c;
}

static bool is_only_ws(const char *s, size_t n) {
    for (size_t i = 0u; i < n; i++) {
        unsigned char b = (unsigned char)s[i];
        if (b != ' ' && b != '\t' && b != '\n' && b != '\r') return false;
    }
    return true;
}

static void clip_hist_push_utf8(const char *utf8, size_t len) {
    if (!utf8 || len == 0u) return;
    if (len > CLIP_ENTRY_MAX_BYTES) len = CLIP_ENTRY_MAX_BYTES;
    while (len > 0u && ((unsigned char)utf8[len - 1u] & 0xC0u) == 0x80u) len--;
    if (len == 0u || is_only_ws(utf8, len)) return;

    uint64_t now = GetTickCount64();
    // Deduplicate & promote existing entry to index 0 (newest first).
    for (uint32_t i = 0u; i < g_clip_hist_count; i++) {
        if (g_clip_hist[i].len == len && memcmp(g_clip_hist[i].text, utf8, len) == 0) {
            ClipHistItem hit = g_clip_hist[i];
            hit.ts_ms = now;
            for (uint32_t j = i; j > 0u; j--) g_clip_hist[j] = g_clip_hist[j - 1u];
            g_clip_hist[0] = hit;
            return;
        }
    }

    char *copy = (char *)malloc(len + 1u);
    if (!copy) return;
    memcpy(copy, utf8, len);
    copy[len] = '\0';

    if (g_clip_hist_count == CLIP_HIST_CAP) {
        free(g_clip_hist[CLIP_HIST_CAP - 1u].text);
        g_clip_hist_count--;
    }
    for (uint32_t j = g_clip_hist_count; j > 0u; j--) {
        g_clip_hist[j] = g_clip_hist[j - 1u];
    }
    g_clip_hist[0].id = g_clip_next_id++;
    g_clip_hist[0].text = copy;
    g_clip_hist[0].len = len;
    g_clip_hist[0].chars = utf8_char_count(copy, len);
    g_clip_hist[0].ts_ms = now;
    g_clip_hist_count++;
}

static bool open_clipboard_retry(void) {
    for (int i = 0; i < 4; i++) {
        if (OpenClipboard(NULL)) return true;
        Sleep(2u);
    }
    return false;
}

static void clip_capture_current(void) {
    if (g_ignore_next_clipboard) {
        g_ignore_next_clipboard = false;
        return;
    }
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return;
    if (!open_clipboard_retry()) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (!h) {
        CloseClipboard();
        return;
    }
    const wchar_t *w = (const wchar_t *)GlobalLock(h);
    if (!w) {
        CloseClipboard();
        return;
    }
    size_t wlen = wcsnlen(w, CLIP_ENTRY_MAX_BYTES);
    if (wlen > 0u) {
        int ulen = WideCharToMultiByte(CP_UTF8, 0, w, (int)wlen, NULL, 0, NULL, NULL);
        if (ulen > 0) {
            char *buf = (char *)malloc((size_t)ulen + 1u);
            if (buf) {
                WideCharToMultiByte(CP_UTF8, 0, w, (int)wlen, buf, ulen, NULL, NULL);
                buf[ulen] = '\0';
                clip_hist_push_utf8(buf, (size_t)ulen);
                free(buf);
            }
        }
    }
    GlobalUnlock(h);
    CloseClipboard();
}

static int32_t write_clipboard_utf8_internal(const uint8_t *utf8, size_t len, bool track_history) {
    if (!open_clipboard_retry()) return WINUI_ERR_FAILED;
    g_ignore_next_clipboard = true;
    EmptyClipboard();
    if (!utf8 || len == 0u) {
        CloseClipboard();
        g_ignore_next_clipboard = false;
        return WINUI_OK;
    }
    int wlen = MultiByteToWideChar(CP_UTF8, 0, (const char *)utf8, (int)len, NULL, 0);
    if (wlen <= 0) {
        CloseClipboard();
        g_ignore_next_clipboard = false;
        return WINUI_ERR_INVALID_ARG;
    }
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, ((size_t)wlen + 1u) * sizeof(wchar_t));
    if (!mem) {
        CloseClipboard();
        g_ignore_next_clipboard = false;
        return WINUI_ERR_FAILED;
    }
    wchar_t *dst = (wchar_t *)GlobalLock(mem);
    if (!dst) {
        GlobalFree(mem);
        CloseClipboard();
        g_ignore_next_clipboard = false;
        return WINUI_ERR_FAILED;
    }
    MultiByteToWideChar(CP_UTF8, 0, (const char *)utf8, (int)len, dst, wlen);
    dst[wlen] = L'\0';
    GlobalUnlock(mem);
    if (!SetClipboardData(CF_UNICODETEXT, mem)) {
        GlobalFree(mem);
        CloseClipboard();
        g_ignore_next_clipboard = false;
        return WINUI_ERR_FAILED;
    }
    CloseClipboard();
    if (track_history) clip_hist_push_utf8((const char *)utf8, len);
    return WINUI_OK;
}

int32_t blood_winui_clipboard_set_text(const uint8_t *utf8, size_t len) {
    return write_clipboard_utf8_internal(utf8, len, true);
}

int32_t blood_winui_clipboard_history_list(uint8_t *out_buf, size_t out_cap, uint64_t *out_len) {
    if (!out_len) return WINUI_ERR_INVALID_ARG;
    uint64_t now = GetTickCount64();
    size_t need = 0u;
    for (uint32_t i = 0u; i < g_clip_hist_count; i++) {
        need += 48u + (g_clip_hist[i].len < CLIP_PREVIEW_MAX_BYTES ? g_clip_hist[i].len : CLIP_PREVIEW_MAX_BYTES) + 4u;
    }
    char *tmp = need > 0u ? (char *)malloc(need + 1u) : NULL;
    size_t pos = 0u;
    if (tmp) {
        for (uint32_t i = 0u; i < g_clip_hist_count; i++) {
            const ClipHistItem *it = &g_clip_hist[i];
            uint64_t age_s = now >= it->ts_ms ? (now - it->ts_ms) / 1000u : 0u;
            char hdr[64];
            int hn = snprintf(hdr, sizeof(hdr), "%u\t%zu\t%llu\t",
                              it->id, it->chars, (unsigned long long)age_s);
            if (hn <= 0) continue;
            memcpy(tmp + pos, hdr, (size_t)hn);
            pos += (size_t)hn;

            size_t plen = it->len < CLIP_PREVIEW_MAX_BYTES ? it->len : CLIP_PREVIEW_MAX_BYTES;
            while (plen > 0u && ((unsigned char)it->text[plen - 1u] & 0xC0u) == 0x80u) plen--;
            bool prev_sp = false;
            for (size_t k = 0u; k < plen; k++) {
                char c = it->text[k];
                if (c == '\r' || c == '\n' || c == '\t') {
                    if (!prev_sp) { tmp[pos++] = ' '; prev_sp = true; }
                } else {
                    tmp[pos++] = c;
                    prev_sp = (c == ' ');
                }
            }
            tmp[pos++] = '\n';
        }
    }
    *out_len = (uint64_t)pos;
    if (pos == 0u) {
        free(tmp);
        return WINUI_OK;
    }
    if (!out_buf || out_cap < pos) {
        free(tmp);
        return WINUI_EMPTY;
    }
    memcpy(out_buf, tmp, pos);
    free(tmp);
    return WINUI_OK;
}

static void send_ctrl_v_paste(void) {
    INPUT in[4];
    memset(in, 0, sizeof(in));
    in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_CONTROL;
    in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = 'V';
    in[2].type = INPUT_KEYBOARD; in[2].ki.wVk = 'V'; in[2].ki.dwFlags = KEYEVENTF_KEYUP;
    in[3].type = INPUT_KEYBOARD; in[3].ki.wVk = VK_CONTROL; in[3].ki.dwFlags = KEYEVENTF_KEYUP;
    (void)SendInput(4u, in, sizeof(INPUT));
}

int32_t blood_winui_clipboard_history_use(uint32_t id, uint32_t do_paste) {
    int32_t found = -1;
    for (uint32_t i = 0u; i < g_clip_hist_count; i++) {
        if (g_clip_hist[i].id == id) { found = (int32_t)i; break; }
    }
    if (found < 0) return WINUI_ERR_NOT_FOUND;

    ClipHistItem hit = g_clip_hist[found];
    hit.ts_ms = GetTickCount64();
    for (int32_t j = found; j > 0; j--) g_clip_hist[j] = g_clip_hist[j - 1];
    g_clip_hist[0] = hit;

    int32_t rc = write_clipboard_utf8_internal((const uint8_t *)hit.text, hit.len, false);
    if (rc != WINUI_OK) return rc;

    HWND prev = g_prev_fg_hwnd;
    if (g_cursor_hwnd && IsWindowVisible(g_cursor_hwnd)) {
        hide_spotlight_window_direct(g_cursor_hwnd, true);
    }
    if (do_paste && prev && IsWindow(prev)) {
        Sleep(55u);
        send_ctrl_v_paste();
    }
    return WINUI_OK;
}

int32_t blood_winui_clipboard_history_clear(void) {
    for (uint32_t i = 0u; i < g_clip_hist_count; i++) {
        free(g_clip_hist[i].text);
        g_clip_hist[i].text = NULL;
    }
    g_clip_hist_count = 0u;
    return WINUI_OK;
}

int32_t blood_winui_clipboard_take_open_request(uint32_t *out_open) {
    if (!out_open) return WINUI_ERR_INVALID_ARG;
    *out_open = g_clip_open_requested ? 1u : 0u;
    g_clip_open_requested = false;
    return WINUI_OK;
}

int32_t blood_winui_window_register_clip_hotkey(uint64_t raw_hwnd, uint32_t id, uint32_t vk, uint32_t mods) {
    HWND hwnd = resolve_target_hwnd(raw_hwnd);
    if (!hwnd || id == 0u || id > 0xBFFFu) return WINUI_ERR_INVALID_ARG;
    ensure_panel_subclass(hwnd);
    if (g_clip_hk_id != 0u) (void)UnregisterHotKey(hwnd, (int)g_clip_hk_id);
    UINT fs = MOD_NOREPEAT;
    if ((mods & 1u) != 0u) fs |= MOD_ALT;
    if ((mods & 2u) != 0u) fs |= MOD_CONTROL;
    if ((mods & 4u) != 0u) fs |= MOD_SHIFT;
    if ((mods & 8u) != 0u) fs |= MOD_WIN;
    if (!RegisterHotKey(hwnd, (int)id, fs, (UINT)vk)) return WINUI_ERR_FAILED;
    g_clip_hk_id = id;
    return WINUI_OK;
}

typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} StrBuf;

static bool strbuf_append(StrBuf *sb, const char *s, size_t n) {
    if (sb->len + n > sb->cap) {
        size_t ncap = sb->cap ? sb->cap * 2u : 4096u;
        while (ncap < sb->len + n) ncap *= 2u;
        char *nd = (char *)realloc(sb->data, ncap);
        if (!nd) return false;
        sb->data = nd;
        sb->cap = ncap;
    }
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    return true;
}

// -----------------------------------------------------------------------------
// Spotlight launcher: Start Menu apps, quick file scan, ShellExecuteW, window helpers
// -----------------------------------------------------------------------------

static bool wide_ends_with_ci(const wchar_t *s, const wchar_t *suffix) {
    size_t sl = wcslen(s);
    size_t xl = wcslen(suffix);
    if (sl < xl) return false;
    return _wcsicmp(s + (sl - xl), suffix) == 0;
}

static bool wide_contains_ci(const wchar_t *hay, const wchar_t *needle) {
    if (!needle || needle[0] == L'\0') return true;
    size_t hl = wcslen(hay);
    size_t nl = wcslen(needle);
    if (nl > hl) return false;
    for (size_t i = 0; i + nl <= hl; i++) {
        if (_wcsnicmp(hay + i, needle, nl) == 0) return true;
    }
    return false;
}

static void append_tsv_pair(StrBuf *sb, const wchar_t *name, const wchar_t *path) {
    char n8[512];
    char p8[1024];
    int nn = WideCharToMultiByte(CP_UTF8, 0, name, -1, n8, (int)sizeof(n8), NULL, NULL);
    int pn = WideCharToMultiByte(CP_UTF8, 0, path, -1, p8, (int)sizeof(p8), NULL, NULL);
    if (nn <= 1 || pn <= 1) return;
    for (char *c = n8; *c; c++) { if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' '; }
    for (char *c = p8; *c; c++) { if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' '; }
    (void)strbuf_append(sb, n8, (size_t)(nn - 1));
    (void)strbuf_append(sb, "\t", 1u);
    (void)strbuf_append(sb, p8, (size_t)(pn - 1));
    (void)strbuf_append(sb, "\n", 1u);
}

static void scan_start_menu_dir(const wchar_t *dir, int depth, StrBuf *sb, size_t *count) {
    if (depth > 4 || *count >= 600u) return;
    wchar_t pattern[MAX_PATH];
    if (swprintf(pattern, MAX_PATH, L"%s\\*", dir) < 0) return;

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0u) continue;
        wchar_t full[MAX_PATH];
        if (swprintf(full, MAX_PATH, L"%s\\%s", dir, fd.cFileName) < 0) continue;

        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u) {
            scan_start_menu_dir(full, depth + 1, sb, count);
        } else if (wide_ends_with_ci(fd.cFileName, L".lnk") || wide_ends_with_ci(fd.cFileName, L".appref-ms")) {
            if (wide_contains_ci(fd.cFileName, L"uninstall") ||
                wide_contains_ci(fd.cFileName, L"readme") ||
                wide_contains_ci(fd.cFileName, L"help")) {
                continue;
            }
            wchar_t stem[MAX_PATH];
            wcsncpy_s(stem, MAX_PATH, fd.cFileName, _TRUNCATE);
            wchar_t *dot = wcsrchr(stem, L'.');
            if (dot) *dot = L'\0';
            if (stem[0] != L'\0') {
                append_tsv_pair(sb, stem, full);
                (*count)++;
            }
        }
    } while (*count < 600u && FindNextFileW(h, &fd));
    FindClose(h);
}

static void fidx_start_background_build(void);

int32_t blood_winui_apps_list(uint8_t *out_buf, size_t out_cap, uint64_t *out_len) {
    if (!out_len) return WINUI_ERR_INVALID_ARG;
    *out_len = 0u;
    // Start (or refresh) the background in-memory file index alongside app indexing.
    fidx_start_background_build();

    StrBuf sb = {0};
    size_t count = 0u;

    wchar_t root[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"ProgramData", root, MAX_PATH);
    if (n > 0 && n < MAX_PATH - 40) {
        wcscat_s(root, MAX_PATH, L"\\Microsoft\\Windows\\Start Menu\\Programs");
        scan_start_menu_dir(root, 0, &sb, &count);
    }
    n = GetEnvironmentVariableW(L"APPDATA", root, MAX_PATH);
    if (n > 0 && n < MAX_PATH - 40) {
        wcscat_s(root, MAX_PATH, L"\\Microsoft\\Windows\\Start Menu\\Programs");
        scan_start_menu_dir(root, 0, &sb, &count);
    }

    *out_len = (uint64_t)sb.len;
    if (sb.len == 0u) {
        free(sb.data);
        return WINUI_OK;
    }
    if (!out_buf || out_cap < sb.len) {
        free(sb.data);
        return WINUI_EMPTY;
    }
    memcpy(out_buf, sb.data, sb.len);
    free(sb.data);
    return WINUI_OK;
}

static bool is_skipped_dir(const wchar_t *name) {
    if (!name || name[0] == L'\0') return true;
    // Skip all dot-prefixed tool/cache dirs (.git, .expo, .next, .cache, .venv, .gradle, etc.).
    if (name[0] == L'.') return true;
    static const wchar_t *const skip[] = {
        L"node_modules", L"__pycache__", L"venv", L"target", L"dist",
        L"build", L"out", L"coverage", L"AppData", L"$RECYCLE.BIN",
        L"System Volume Information", L"bin", L"obj", L"site-packages",
        L"DerivedData", L"Pods", L"npm-cache", L"Caches", L"Cache",
        L"Temp", L"tmp"
    };
    for (size_t i = 0; i < sizeof(skip) / sizeof(skip[0]); i++) {
        if (_wcsicmp(name, skip[i]) == 0) return true;
    }
    return false;
}

static bool is_noise_file(const wchar_t *name) {
    return wide_ends_with_ci(name, L".lnk") ||
           wide_ends_with_ci(name, L".url") ||
           wide_ends_with_ci(name, L".tmp") ||
           _wcsicmp(name, L"desktop.ini") == 0 ||
           _wcsicmp(name, L"thumbs.db") == 0;
}

// -----------------------------------------------------------------------------
// Compact flat-arena BFS in-memory file index
//   - Deduplicates unique directory paths once (~15k dirs vs 150k full paths)
//   - Stores basenames in a single contiguous UTF-8 arena (zero per-file mallocs)
//   - 12-byte IndexedFile entry (~6 MB total for 150k files vs ~120+ MB before!)
//   - Pre-computed per-directory token bitmask for fast deep path + name search
// -----------------------------------------------------------------------------

typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} StrArena;

static uint32_t arena_push(StrArena *a, const char *s, size_t n) {
    if (a->len + n + 1u > a->cap) {
        size_t ncap = a->cap ? a->cap * 2u : 65536u;
        while (ncap < a->len + n + 1u) ncap *= 2u;
        char *nd = (char *)realloc(a->data, ncap);
        if (!nd) return UINT32_MAX;
        a->data = nd;
        a->cap = ncap;
    }
    uint32_t off = (uint32_t)a->len;
    memcpy(a->data + a->len, s, n);
    a->data[a->len + n] = '\0';
    a->len += n + 1u;
    return off;
}

typedef struct {
    uint32_t path_off;
    uint16_t path_len;
    uint8_t  depth;
} IndexedDir;

typedef struct {
    uint32_t dir_id;
    uint32_t name_off;
    uint16_t name_len;
    uint8_t  depth;
} IndexedFile;

typedef struct {
    IndexedDir  *dirs;
    size_t       dirs_len;
    size_t       dirs_cap;
    IndexedFile *items;
    size_t       items_len;
    size_t       items_cap;
    StrArena     dir_arena;
    StrArena     name_arena;
} FidxSnapshot;

static CRITICAL_SECTION g_fidx_cs;
static bool             g_fidx_cs_init = false;
static bool             g_fidx_started = false;
static bool             g_fidx_building = false;
static FidxSnapshot     g_fidx = {0};

#define WINUI_MAX_INDEXED_FILES 150000u
#define WINUI_MAX_BFS_QUEUE     40000u

static void fidx_ensure_cs(void) {
    if (!g_fidx_cs_init) {
        InitializeCriticalSection(&g_fidx_cs);
        g_fidx_cs_init = true;
    }
}

static void fidx_snap_free(FidxSnapshot *s) {
    free(s->dirs);
    free(s->items);
    free(s->dir_arena.data);
    free(s->name_arena.data);
    memset(s, 0, sizeof(*s));
}

static char *dup_lower_ascii(const char *s, size_t n) {
    char *out = (char *)malloc(n + 1u);
    if (!out) return NULL;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        out[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32u) : (char)c;
    }
    out[n] = '\0';
    return out;
}

static inline unsigned char ascii_lc(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + 32u) : c;
}

static bool ascii_contains_ci_len(const char *hay, size_t hlen, const char *needle_low, size_t nlen) {
    if (nlen == 0u) return true;
    if (nlen > hlen) return false;
    unsigned char first = (unsigned char)needle_low[0];
    size_t limit = hlen - nlen;
    for (size_t i = 0u; i <= limit; i++) {
        if (ascii_lc((unsigned char)hay[i]) != first) continue;
        size_t k = 1u;
        while (k < nlen && ascii_lc((unsigned char)hay[i + k]) == (unsigned char)needle_low[k]) k++;
        if (k == nlen) return true;
    }
    return false;
}

static bool ascii_eq_ci_len(const char *hay, size_t hlen, const char *needle_low, size_t nlen) {
    if (hlen != nlen) return false;
    for (size_t i = 0u; i < nlen; i++) {
        if (ascii_lc((unsigned char)hay[i]) != (unsigned char)needle_low[i]) return false;
    }
    return true;
}

static bool ascii_prefix_ci_len(const char *hay, size_t hlen, const char *needle_low, size_t nlen) {
    if (nlen > hlen) return false;
    for (size_t i = 0u; i < nlen; i++) {
        if (ascii_lc((unsigned char)hay[i]) != (unsigned char)needle_low[i]) return false;
    }
    return true;
}

static uint32_t fidx_add_dir(FidxSnapshot *s, const wchar_t *path_w, uint8_t depth) {
    char p8[1024];
    int pn = WideCharToMultiByte(CP_UTF8, 0, path_w, -1, p8, (int)sizeof(p8), NULL, NULL);
    if (pn <= 1) return UINT32_MAX;
    size_t plen = (size_t)(pn - 1);
    while (plen > 1u && (p8[plen - 1u] == '\\' || p8[plen - 1u] == '/')) plen--;
    for (size_t i = 0; i < plen; i++) {
        if (p8[i] == '\t' || p8[i] == '\n' || p8[i] == '\r') p8[i] = ' ';
    }
    if (plen > 65535u) plen = 65535u;
    if (s->dirs_len >= s->dirs_cap) {
        size_t ncap = s->dirs_cap ? s->dirs_cap * 2u : 1024u;
        IndexedDir *nd = (IndexedDir *)realloc(s->dirs, ncap * sizeof(IndexedDir));
        if (!nd) return UINT32_MAX;
        s->dirs = nd;
        s->dirs_cap = ncap;
    }
    uint32_t off = arena_push(&s->dir_arena, p8, plen);
    if (off == UINT32_MAX) return UINT32_MAX;
    uint32_t id = (uint32_t)s->dirs_len++;
    s->dirs[id].path_off = off;
    s->dirs[id].path_len = (uint16_t)plen;
    s->dirs[id].depth = depth;
    return id;
}

static void fidx_add_entry(FidxSnapshot *s, uint32_t dir_id, const wchar_t *name_w, uint8_t depth) {
    if (dir_id == UINT32_MAX || s->items_len >= WINUI_MAX_INDEXED_FILES) return;
    char n8[512];
    int nn = WideCharToMultiByte(CP_UTF8, 0, name_w, -1, n8, (int)sizeof(n8), NULL, NULL);
    if (nn <= 1) return;
    size_t nlen = (size_t)(nn - 1);
    for (size_t i = 0; i < nlen; i++) {
        if (n8[i] == '\t' || n8[i] == '\n' || n8[i] == '\r') n8[i] = ' ';
    }
    if (nlen > 65535u) nlen = 65535u;
    if (s->items_len >= s->items_cap) {
        size_t ncap = s->items_cap ? s->items_cap * 2u : 4096u;
        IndexedFile *na = (IndexedFile *)realloc(s->items, ncap * sizeof(IndexedFile));
        if (!na) return;
        s->items = na;
        s->items_cap = ncap;
    }
    uint32_t noff = arena_push(&s->name_arena, n8, nlen);
    if (noff == UINT32_MAX) return;
    size_t idx = s->items_len++;
    s->items[idx].dir_id = dir_id;
    s->items[idx].name_off = noff;
    s->items[idx].name_len = (uint16_t)nlen;
    s->items[idx].depth = depth;
}

static void fidx_publish_clone(const FidxSnapshot *src) {
    if (src->items_len == 0u) return;
    FidxSnapshot c = {0};
    size_t db = src->dirs_len * sizeof(IndexedDir);
    size_t ib = src->items_len * sizeof(IndexedFile);
    c.dirs = db ? (IndexedDir *)malloc(db) : NULL;
    c.items = ib ? (IndexedFile *)malloc(ib) : NULL;
    c.dir_arena.data = src->dir_arena.len ? (char *)malloc(src->dir_arena.len) : NULL;
    c.name_arena.data = src->name_arena.len ? (char *)malloc(src->name_arena.len) : NULL;
    if ((db && !c.dirs) || (ib && !c.items) ||
        (src->dir_arena.len && !c.dir_arena.data) ||
        (src->name_arena.len && !c.name_arena.data)) {
        fidx_snap_free(&c);
        return;
    }
    if (db) memcpy(c.dirs, src->dirs, db);
    if (ib) memcpy(c.items, src->items, ib);
    if (src->dir_arena.len) memcpy(c.dir_arena.data, src->dir_arena.data, src->dir_arena.len);
    if (src->name_arena.len) memcpy(c.name_arena.data, src->name_arena.data, src->name_arena.len);
    c.dirs_len = c.dirs_cap = src->dirs_len;
    c.items_len = c.items_cap = src->items_len;
    c.dir_arena.len = c.dir_arena.cap = src->dir_arena.len;
    c.name_arena.len = c.name_arena.cap = src->name_arena.len;

    EnterCriticalSection(&g_fidx_cs);
    FidxSnapshot old = g_fidx;
    g_fidx = c;
    LeaveCriticalSection(&g_fidx_cs);
    fidx_snap_free(&old);
}

typedef struct {
    wchar_t *path;
    uint32_t dir_id;
    uint8_t  depth;
} BfsDir;

static bool bfs_push(BfsDir **q, size_t *qtail, size_t *qcap, const wchar_t *path, uint32_t dir_id, uint8_t depth) {
    if (*qtail >= WINUI_MAX_BFS_QUEUE || dir_id == UINT32_MAX) return false;
    if (*qtail >= *qcap) {
        size_t ncap = (*qcap == 0u) ? 2048u : (*qcap * 2u);
        BfsDir *nq = (BfsDir *)realloc(*q, ncap * sizeof(BfsDir));
        if (!nq) return false;
        *q = nq;
        *qcap = ncap;
    }
    size_t wl = wcslen(path);
    wchar_t *copy = (wchar_t *)malloc((wl + 1u) * sizeof(wchar_t));
    if (!copy) return false;
    memcpy(copy, path, (wl + 1u) * sizeof(wchar_t));
    (*q)[*qtail].path = copy;
    (*q)[*qtail].dir_id = dir_id;
    (*q)[*qtail].depth = depth;
    (*qtail)++;
    return true;
}

static DWORD WINAPI fidx_worker_thread(LPVOID lp) {
    (void)lp;
    FidxSnapshot tmp = {0};

    BfsDir *q = NULL;
    size_t qhead = 0u;
    size_t qtail = 0u;
    size_t qcap = 0u;

    wchar_t home[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH);
    if (n > 0 && n < MAX_PATH - 32) {
        uint32_t home_id = fidx_add_dir(&tmp, home, 0u);
        const wchar_t *priority[6] = {
            L"\\Downloads", L"\\Desktop", L"\\Documents",
            L"\\Pictures", L"\\Videos", L"\\Music"
        };
        for (int i = 0; i < 6; i++) {
            wchar_t folder[512];
            if (swprintf(folder, 512, L"%s%s", home, priority[i]) >= 0) {
                uint32_t did = fidx_add_dir(&tmp, folder, 0u);
                (void)bfs_push(&q, &qtail, &qcap, folder, did, 0u);
            }
        }
        wchar_t hpat[512];
        if (swprintf(hpat, 512, L"%s\\*", home) >= 0) {
            WIN32_FIND_DATAW hfd;
            HANDLE hh = FindFirstFileExW(hpat, FindExInfoBasic, &hfd, FindExSearchNameMatch, NULL, 0u);
            if (hh != INVALID_HANDLE_VALUE) {
                do {
                    if (wcscmp(hfd.cFileName, L".") == 0 || wcscmp(hfd.cFileName, L"..") == 0) continue;
                    if ((hfd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0u) continue;
                    if ((hfd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0u) {
                        if (!is_noise_file(hfd.cFileName)) {
                            fidx_add_entry(&tmp, home_id, hfd.cFileName, 0u);
                        }
                        continue;
                    }
                    if (is_skipped_dir(hfd.cFileName)) continue;
                    bool already = false;
                    for (int i = 0; i < 6; i++) {
                        if (_wcsicmp(hfd.cFileName, priority[i] + 1) == 0) { already = true; break; }
                    }
                    if (already) continue;
                    wchar_t hfull[512];
                    if (swprintf(hfull, 512, L"%s\\%s", home, hfd.cFileName) >= 0) {
                        fidx_add_entry(&tmp, home_id, hfd.cFileName, 0u);
                        uint32_t did = fidx_add_dir(&tmp, hfull, 1u);
                        (void)bfs_push(&q, &qtail, &qcap, hfull, did, 1u);
                    }
                } while (FindNextFileW(hh, &hfd));
                FindClose(hh);
            }
        }
    }

    wchar_t onedrive[MAX_PATH];
    DWORD on = GetEnvironmentVariableW(L"OneDrive", onedrive, MAX_PATH);
    if (on > 0 && on < MAX_PATH - 32) {
        uint32_t od_id = fidx_add_dir(&tmp, onedrive, 0u);
        (void)bfs_push(&q, &qtail, &qcap, onedrive, od_id, 0u);
    }

    bool published_shallow = false;
    size_t last_publish = 0u;
    while (qhead < qtail && tmp.items_len < WINUI_MAX_INDEXED_FILES) {
        BfsDir cur = q[qhead++];
        if (!published_shallow && cur.depth >= 2u) {
            fidx_publish_clone(&tmp);
            published_shallow = true;
            last_publish = tmp.items_len;
        }
        wchar_t pattern[512];
        if (swprintf(pattern, 512, L"%s\\*", cur.path) >= 0) {
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileExW(pattern, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0u) continue;
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u) {
                        if (is_skipped_dir(fd.cFileName)) continue;
                        fidx_add_entry(&tmp, cur.dir_id, fd.cFileName, cur.depth);
                        if (cur.depth < 7u) {
                            wchar_t full[512];
                            if (swprintf(full, 512, L"%s\\%s", cur.path, fd.cFileName) >= 0) {
                                uint32_t child_id = fidx_add_dir(&tmp, full, (uint8_t)(cur.depth + 1u));
                                (void)bfs_push(&q, &qtail, &qcap, full, child_id, (uint8_t)(cur.depth + 1u));
                            }
                        }
                    } else if (!is_noise_file(fd.cFileName)) {
                        fidx_add_entry(&tmp, cur.dir_id, fd.cFileName, cur.depth);
                    }
                } while (tmp.items_len < WINUI_MAX_INDEXED_FILES && FindNextFileW(h, &fd));
                FindClose(h);
            }
        }
        if (published_shallow && (tmp.items_len - last_publish) >= 35000u) {
            fidx_publish_clone(&tmp);
            last_publish = tmp.items_len;
        }
    }

    for (size_t i = 0; i < qtail; i++) free(q[i].path);
    free(q);

    // Zero-copy swap final compact snapshot directly into global index!
    EnterCriticalSection(&g_fidx_cs);
    FidxSnapshot old = g_fidx;
    g_fidx = tmp;
    g_fidx_building = false;
    LeaveCriticalSection(&g_fidx_cs);

    fidx_snap_free(&old);
    return 0;
}

static void fidx_start_background_build(void) {
    fidx_ensure_cs();
    EnterCriticalSection(&g_fidx_cs);
    bool should_start = !g_fidx_building;
    if (should_start) {
        g_fidx_started = true;
        g_fidx_building = true;
    }
    LeaveCriticalSection(&g_fidx_cs);
    if (should_start) {
        HANDLE th = CreateThread(NULL, 0, fidx_worker_thread, NULL, 0, NULL);
        if (th) CloseHandle(th);
        else {
            EnterCriticalSection(&g_fidx_cs);
            g_fidx_building = false;
            LeaveCriticalSection(&g_fidx_cs);
        }
    }
}

typedef struct {
    size_t idx;
    int32_t score;
} FileHit;

#define WINUI_MAX_FILE_HITS 80u

int32_t blood_winui_files_list(const uint8_t *query_utf8, size_t query_len,
                               uint8_t *out_buf, size_t out_cap, uint64_t *out_len) {
    if (!out_len) return WINUI_ERR_INVALID_ARG;
    *out_len = 0u;
    if (!query_utf8 || query_len == 0u) return WINUI_OK;

    fidx_ensure_cs();
    if (!g_fidx_started) {
        fidx_start_background_build();
    }

    char *qlow = dup_lower_ascii((const char *)query_utf8, query_len);
    if (!qlow) return WINUI_ERR_FAILED;

    char *toks[8];
    size_t toklens[8];
    size_t ntoks = 0u;
    char *p = qlow;
    while (*p && ntoks < 8u) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        toks[ntoks] = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        toklens[ntoks] = (size_t)(p - toks[ntoks]);
        ntoks++;
        if (*p) { *p = '\0'; p++; }
    }
    if (ntoks == 0u) {
        free(qlow);
        return WINUI_OK;
    }

    uint8_t full_mask = (uint8_t)((1u << ntoks) - 1u);
    FileHit top[WINUI_MAX_FILE_HITS];
    size_t ntop = 0u;

    EnterCriticalSection(&g_fidx_cs);
    // Pre-compute per-directory token mask ONCE per unique directory (~15 KB vs 150k path scans!).
    uint8_t *dir_mask = g_fidx.dirs_len ? (uint8_t *)malloc(g_fidx.dirs_len) : NULL;
    if (dir_mask) {
        for (size_t d = 0u; d < g_fidx.dirs_len; d++) {
            const char *dp = g_fidx.dir_arena.data + g_fidx.dirs[d].path_off;
            size_t dl = g_fidx.dirs[d].path_len;
            uint8_t m = 0u;
            for (size_t k = 0u; k < ntoks; k++) {
                if (ascii_contains_ci_len(dp, dl, toks[k], toklens[k])) {
                    m |= (uint8_t)(1u << k);
                }
            }
            dir_mask[d] = m;
        }
    }

    for (size_t i = 0u; i < g_fidx.items_len; i++) {
        const IndexedFile *f = &g_fidx.items[i];
        const char *nm = g_fidx.name_arena.data + f->name_off;
        size_t nl = f->name_len;

        uint8_t dm = dir_mask ? dir_mask[f->dir_id] : 0u;
        uint8_t need = (uint8_t)(full_mask & ~dm);
        if (need != 0u) {
            bool ok = true;
            for (size_t k = 0u; k < ntoks; k++) {
                if ((need & (uint8_t)(1u << k)) != 0u) {
                    if (!ascii_contains_ci_len(nm, nl, toks[k], toklens[k])) {
                        ok = false;
                        break;
                    }
                }
            }
            if (!ok) continue;
        }

        // Check if every token matches the filename itself for strong ranking.
        bool all_in_name = true;
        for (size_t k = 0u; k < ntoks; k++) {
            if (!ascii_contains_ci_len(nm, nl, toks[k], toklens[k])) {
                all_in_name = false;
                break;
            }
        }

        int32_t score = 0;
        if (all_in_name) {
            if (ntoks == 1u && ascii_eq_ci_len(nm, nl, toks[0], toklens[0])) score = 1000;
            else if (ntoks == 1u && ascii_prefix_ci_len(nm, nl, toks[0], toklens[0])) score = 850;
            else score = 650;
        } else {
            score = 320;
        }
        score -= (int32_t)f->depth * 18;
        if (nl < 60u) score += (int32_t)(60u - nl) / 3;

        if (ntop < WINUI_MAX_FILE_HITS) {
            top[ntop].idx = i;
            top[ntop].score = score;
            ntop++;
        } else {
            size_t min_j = 0u;
            for (size_t j = 1u; j < ntop; j++) {
                if (top[j].score < top[min_j].score) min_j = j;
            }
            if (score > top[min_j].score) {
                top[min_j].idx = i;
                top[min_j].score = score;
            }
        }
    }
    free(dir_mask);

    for (size_t i = 1u; i < ntop; i++) {
        FileHit key = top[i];
        size_t j = i;
        while (j > 0u && top[j - 1u].score < key.score) {
            top[j] = top[j - 1u];
            j--;
        }
        top[j] = key;
    }

    StrBuf sb = {0};
    for (size_t i = 0u; i < ntop; i++) {
        const IndexedFile *f = &g_fidx.items[top[i].idx];
        const IndexedDir *d = &g_fidx.dirs[f->dir_id];
        const char *dp = g_fidx.dir_arena.data + d->path_off;
        const char *nm = g_fidx.name_arena.data + f->name_off;
        (void)strbuf_append(&sb, nm, f->name_len);
        (void)strbuf_append(&sb, "\t", 1u);
        (void)strbuf_append(&sb, dp, d->path_len);
        (void)strbuf_append(&sb, "\\", 1u);
        (void)strbuf_append(&sb, nm, f->name_len);
        (void)strbuf_append(&sb, "\n", 1u);
    }
    LeaveCriticalSection(&g_fidx_cs);
    free(qlow);

    *out_len = (uint64_t)sb.len;
    if (sb.len == 0u) {
        free(sb.data);
        return WINUI_OK;
    }
    if (!out_buf || out_cap < sb.len) {
        free(sb.data);
        return WINUI_EMPTY;
    }
    memcpy(out_buf, sb.data, sb.len);
    free(sb.data);
    return WINUI_OK;
}

int32_t blood_winui_shell_open(const uint8_t *target_utf8, size_t target_len) {
    if (!target_utf8 || target_len == 0u || target_len > 2048u) return WINUI_ERR_INVALID_ARG;
    wchar_t wtarget[2048];
    if (utf8_to_wide_buf(target_utf8, target_len, wtarget, 2048u) == 0u) return WINUI_ERR_INVALID_ARG;
    INT_PTR rc = (INT_PTR)ShellExecuteW(NULL, L"open", wtarget, NULL, NULL, SW_SHOWNORMAL);
    return rc > 32 ? WINUI_OK : WINUI_ERR_FAILED;
}

int32_t blood_winui_window_set_visible(uint64_t raw_hwnd, uint32_t visible) {
    HWND hwnd = resolve_target_hwnd(raw_hwnd);
    if (!hwnd) return WINUI_ERR_NOT_FOUND;
    if (visible) {
        HWND cur_fg = GetForegroundWindow();
        if (cur_fg && cur_fg != hwnd && cur_fg != g_tray.hwnd) {
            g_prev_fg_hwnd = cur_fg;
        }
        g_suppress_deactivate = true;
        ShowWindow(hwnd, SW_SHOW);
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        g_hovered_row = -1;
        g_tracking_leave = false;
        g_just_shown = true;
        g_last_show_ms = GetTickCount64();
        BringWindowToTop(hwnd);
        SetForegroundWindow(hwnd);
        SetFocus(hwnd);
        g_suppress_deactivate = false;
    } else {
        hide_spotlight_window_direct(hwnd, true);
    }
    return WINUI_OK;
}

int32_t blood_winui_window_take_visibility_event(uint64_t raw_hwnd, uint32_t *out_visible, uint32_t *out_just_shown) {
    HWND hwnd = resolve_target_hwnd(raw_hwnd);
    if (!hwnd) {
        if (out_visible) *out_visible = 0u;
        if (out_just_shown) *out_just_shown = 0u;
        return WINUI_ERR_NOT_FOUND;
    }
    if (out_visible) *out_visible = IsWindowVisible(hwnd) ? 1u : 0u;
    if (out_just_shown) {
        *out_just_shown = g_just_shown ? 1u : 0u;
        g_just_shown = false;
    }
    return WINUI_OK;
}

int32_t blood_winui_window_center(uint64_t raw_hwnd, int32_t width, int32_t height, uint32_t top_pct) {
    HWND hwnd = resolve_target_hwnd(raw_hwnd);
    if (!hwnd) return WINUI_ERR_NOT_FOUND;
    POINT pt = {0, 0};
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return WINUI_ERR_FAILED;

    RECT wa = mi.rcWork;
    int32_t mw = wa.right - wa.left;
    int32_t mh = wa.bottom - wa.top;
    int32_t w = width > 0 ? width : 680;
    int32_t h = height > 0 ? height : 440;
    UINT dpi = GetDpiForWindow(hwnd);
    if (dpi >= 96u) {
        w = MulDiv(w, (int)dpi, 96);
        h = MulDiv(h, (int)dpi, 96);
    }
    int32_t pct = top_pct <= 80u ? (int32_t)top_pct : 20;
    int32_t x = wa.left + (mw - w) / 2;
    int32_t y = wa.top + (mh * pct) / 100;
    if (y < wa.top) y = wa.top;
    BOOL ok = SetWindowPos(hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
    return ok ? WINUI_OK : WINUI_ERR_FAILED;
}

int32_t blood_winui_window_set_height(uint64_t raw_hwnd, int32_t width, int32_t height) {
    HWND hwnd = resolve_target_hwnd(raw_hwnd);
    if (!hwnd) return WINUI_ERR_NOT_FOUND;
    UINT dpi = GetDpiForWindow(hwnd);
    if (dpi < 96u) dpi = 96u;
    int32_t w = MulDiv(width > 0 ? width : 680, (int)dpi, 96);
    int32_t h = MulDiv(height > 0 ? height : 60, (int)dpi, 96);
    RECT wr;
    if (GetWindowRect(hwnd, &wr) && (wr.right - wr.left) == w && (wr.bottom - wr.top) == h) {
        return WINUI_OK;
    }
    BOOL ok = SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, w, h, SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER);
    return ok ? WINUI_OK : WINUI_ERR_FAILED;
}

int32_t blood_winui_window_set_cursor_zones(uint64_t raw_hwnd, int32_t search_h_pt, int32_t list_top_pt,
                                            int32_t row_h_pt, uint32_t row_count) {
    HWND hwnd = resolve_target_hwnd(raw_hwnd);
    if (!hwnd) return WINUI_ERR_NOT_FOUND;
    ensure_panel_subclass(hwnd);
    g_use_cursor_zones = true;
    g_zone_search_h_pt = search_h_pt;
    g_zone_list_top_pt = list_top_pt;
    g_zone_row_h_pt = row_h_pt > 0 ? row_h_pt : 44;
    g_zone_row_count = row_count;
    POINT pt;
    if (GetCursorPos(&pt) && WindowFromPoint(pt) == hwnd && ScreenToClient(hwnd, &pt)) {
        g_hovered_row = hovered_row_for_point(hwnd, pt);
        SetCursor(cursor_for_client_point(hwnd, pt));
    } else {
        g_hovered_row = -1;
    }
    return WINUI_OK;
}

int32_t blood_winui_window_get_hovered_row(int32_t *out_row) {
    if (!out_row) return WINUI_ERR_INVALID_ARG;
    *out_row = g_hovered_row;
    return WINUI_OK;
}

int32_t blood_winui_window_register_hotkey(uint64_t raw_hwnd, uint32_t id, uint32_t vk, uint32_t mods,
                                           int32_t panel_w, int32_t panel_h) {
    HWND hwnd = resolve_target_hwnd(raw_hwnd);
    if (!hwnd || id == 0u || id > 0xBFFFu) return WINUI_ERR_INVALID_ARG;
    ensure_panel_subclass(hwnd);
    if (g_panel_hk_id != 0u) (void)UnregisterHotKey(hwnd, (int)g_panel_hk_id);
    UINT fs = MOD_NOREPEAT;
    if ((mods & 1u) != 0u) fs |= MOD_ALT;
    if ((mods & 2u) != 0u) fs |= MOD_CONTROL;
    if ((mods & 4u) != 0u) fs |= MOD_SHIFT;
    if ((mods & 8u) != 0u) fs |= MOD_WIN;
    if (!RegisterHotKey(hwnd, (int)id, fs, (UINT)vk)) return WINUI_ERR_FAILED;
    g_panel_hk_id = id;
    g_panel_hk_w = panel_w > 0 ? panel_w : 680;
    g_panel_hk_h = panel_h > 0 ? panel_h : 60;
    return WINUI_OK;
}

int32_t blood_winui_window_trim_memory(void) {
    return EmptyWorkingSet(GetCurrentProcess()) ? WINUI_OK : WINUI_ERR_FAILED;
}

int32_t blood_winui_hide_console(void) {
    HWND con = GetConsoleWindow();
    if (con) {
        ShowWindow(con, SW_HIDE);
    }
    (void)FreeConsole();
    return WINUI_OK;
}

// Extracts the REAL original full-color Windows shell icon (.lnk / .exe / file) as straight-alpha RGBA8.
int32_t blood_winui_extract_icon_rgba(const uint8_t *path_utf8, size_t path_len, uint32_t size,
                                      uint8_t *out_rgba, size_t out_cap) {
    if (!path_utf8 || path_len == 0u || !out_rgba || size == 0u || size > 128u) {
        return WINUI_ERR_INVALID_ARG;
    }
    size_t need = (size_t)size * (size_t)size * 4u;
    if (out_cap < need) return WINUI_ERR_INVALID_ARG;

    wchar_t wpath[1024];
    if (utf8_to_wide_buf(path_utf8, path_len, wpath, 1024u) == 0u) return WINUI_ERR_INVALID_ARG;

    (void)CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    HBITMAP hbmp = NULL;
    IShellItemImageFactory *factory = NULL;
    if (SUCCEEDED(SHCreateItemFromParsingName(wpath, NULL, &IID_IShellItemImageFactory, (void **)&factory)) && factory) {
        SIZE sz = { (LONG)size, (LONG)size };
        (void)factory->lpVtbl->GetImage(factory, sz, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &hbmp);
        factory->lpVtbl->Release(factory);
    }

    if (!hbmp) {
        // Fallback: SHGetFileInfoW icon drawn onto a 32-bit DIB.
        SHFILEINFOW sfi;
        memset(&sfi, 0, sizeof(sfi));
        if (!SHGetFileInfoW(wpath, 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) || !sfi.hIcon) {
            return WINUI_ERR_NOT_FOUND;
        }
        BITMAPV5HEADER bi;
        memset(&bi, 0, sizeof(bi));
        bi.bV5Size = sizeof(bi);
        bi.bV5Width = (LONG)size;
        bi.bV5Height = -(LONG)size;
        bi.bV5Planes = 1;
        bi.bV5BitCount = 32;
        bi.bV5Compression = BI_BITFIELDS;
        bi.bV5RedMask = 0x00FF0000u;
        bi.bV5GreenMask = 0x0000FF00u;
        bi.bV5BlueMask = 0x000000FFu;
        bi.bV5AlphaMask = 0xFF000000u;
        void *bits = NULL;
        HDC sc = GetDC(NULL);
        HDC mem = CreateCompatibleDC(sc);
        hbmp = CreateDIBSection(sc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (hbmp && bits) {
            memset(bits, 0, need);
            HGDIOBJ old = SelectObject(mem, hbmp);
            DrawIconEx(mem, 0, 0, sfi.hIcon, (int)size, (int)size, 0, NULL, DI_NORMAL);
            SelectObject(mem, old);
        }
        DeleteDC(mem);
        ReleaseDC(NULL, sc);
        DestroyIcon(sfi.hIcon);
        if (!hbmp) return WINUI_ERR_FAILED;
    }

    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = (LONG)size;
    bmi.bmiHeader.biHeight = -(LONG)size; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    uint8_t *bgra = (uint8_t *)malloc(need);
    if (!bgra) {
        DeleteObject(hbmp);
        return WINUI_ERR_FAILED;
    }
    HDC dc = GetDC(NULL);
    int rows = GetDIBits(dc, hbmp, 0u, size, bgra, &bmi, DIB_RGB_COLORS);
    ReleaseDC(NULL, dc);
    DeleteObject(hbmp);
    if (rows <= 0) {
        free(bgra);
        return WINUI_ERR_FAILED;
    }

    // Convert BGRA -> straight-alpha RGBA (and detect all-zero alpha legacy icons).
    bool any_alpha = false;
    size_t count = (size_t)size * (size_t)size;
    for (size_t i = 0; i < count; i++) {
        if (bgra[i * 4u + 3u] != 0u) { any_alpha = true; break; }
    }
    for (size_t i = 0; i < count; i++) {
        uint8_t b = bgra[i * 4u + 0u];
        uint8_t g = bgra[i * 4u + 1u];
        uint8_t r = bgra[i * 4u + 2u];
        uint8_t a = any_alpha ? bgra[i * 4u + 3u] : ((r | g | b) ? 255u : 0u);
        out_rgba[i * 4u + 0u] = r;
        out_rgba[i * 4u + 1u] = g;
        out_rgba[i * 4u + 2u] = b;
        out_rgba[i * 4u + 3u] = a;
    }
    free(bgra);
    return WINUI_OK;
}

int32_t blood_winui_system_action(uint32_t action_id) {
    switch (action_id) {
        case 1u: // Lock workstation
            return LockWorkStation() ? WINUI_OK : WINUI_ERR_FAILED;
        case 2u: { // Empty Recycle Bin
            HRESULT hr = SHEmptyRecycleBinW(NULL, NULL, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
            return SUCCEEDED(hr) ? WINUI_OK : WINUI_ERR_FAILED;
        }
        case 3u: // Windows Settings
            return ((INT_PTR)ShellExecuteW(NULL, L"open", L"ms-settings:", NULL, NULL, SW_SHOWNORMAL) > 32) ? WINUI_OK : WINUI_ERR_FAILED;
        case 4u: // Task Manager
            return ((INT_PTR)ShellExecuteW(NULL, L"open", L"taskmgr.exe", NULL, NULL, SW_SHOWNORMAL) > 32) ? WINUI_OK : WINUI_ERR_FAILED;
        case 5u: { // Windows Terminal (fallback PowerShell)
            INT_PTR rc = (INT_PTR)ShellExecuteW(NULL, L"open", L"wt.exe", NULL, NULL, SW_SHOWNORMAL);
            if (rc > 32) return WINUI_OK;
            rc = (INT_PTR)ShellExecuteW(NULL, L"open", L"powershell.exe", NULL, NULL, SW_SHOWNORMAL);
            return rc > 32 ? WINUI_OK : WINUI_ERR_FAILED;
        }
        case 6u: // File Explorer
            return ((INT_PTR)ShellExecuteW(NULL, L"open", L"explorer.exe", NULL, NULL, SW_SHOWNORMAL) > 32) ? WINUI_OK : WINUI_ERR_FAILED;
        default:
            return WINUI_ERR_INVALID_ARG;
    }
}
