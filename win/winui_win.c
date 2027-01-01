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
static bool g_shell_com;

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
static bool     g_clip_open_requested = false;
static int32_t  g_panel_hk_w = 680;
static int32_t  g_panel_hk_h = 60;
static bool     g_just_shown = false;
static bool     g_suppress_deactivate = false;
static uint64_t g_last_show_ms = 0u;
static HWND     g_prev_fg_hwnd = NULL;

#define PANEL_HOVER_MESSAGE (WM_APP + 81)
static bool panel_owns(HWND hwnd);
static int panel_hit(HWND hwnd, POINT pt);

static int32_t hovered_row_for_point(HWND hwnd, POINT pt) {
    if (panel_owns(hwnd)) return panel_hit(hwnd, pt);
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
    if (panel_hit(hwnd, pt) >= 0) return LoadCursorW(NULL, IDC_HAND);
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
        PostMessageW(hwnd, panel_owns(hwnd) ? PANEL_HOVER_MESSAGE : WM_NULL, 0, 0);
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
        SetWindowLongPtrW(g_cursor_hwnd, GWLP_WNDPROC, (LONG_PTR)g_cursor_orig_proc);
    }
    g_cursor_orig_proc = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)cursor_subclass_proc);
    g_cursor_hwnd = g_cursor_orig_proc ? hwnd : NULL;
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

static bool open_clipboard_retry(void) {
    for (int i = 0; i < 4; i++) {
        if (OpenClipboard(g_cursor_hwnd)) return true;
        Sleep(2u);
    }
    return false;
}

int32_t blood_winui_clipboard_set_text(const uint8_t *utf8, size_t len) {
    if (!open_clipboard_retry()) return WINUI_ERR_FAILED;
    EmptyClipboard();
    if (!utf8 || len == 0u) {
        CloseClipboard();
        return WINUI_OK;
    }
    int wlen = MultiByteToWideChar(CP_UTF8, 0, (const char *)utf8, (int)len, NULL, 0);
    if (wlen <= 0) {
        CloseClipboard();
        return WINUI_ERR_INVALID_ARG;
    }
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, ((size_t)wlen + 1u) * sizeof(wchar_t));
    if (!mem) {
        CloseClipboard();
        return WINUI_ERR_FAILED;
    }
    wchar_t *dst = (wchar_t *)GlobalLock(mem);
    if (!dst) {
        GlobalFree(mem);
        CloseClipboard();
        return WINUI_ERR_FAILED;
    }
    MultiByteToWideChar(CP_UTF8, 0, (const char *)utf8, (int)len, dst, wlen);
    dst[wlen] = L'\0';
    GlobalUnlock(mem);
    if (!SetClipboardData(CF_UNICODETEXT, mem)) {
        GlobalFree(mem);
        CloseClipboard();
        return WINUI_ERR_FAILED;
    }
    CloseClipboard();
    return WINUI_OK;
}

#include "clipboard_history.inc"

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
    HistoryRequest req={0};
    for (size_t i=0; i<HISTORY_LIMIT; ++i) {
        if (history_keys[i].token==id) { req.restore=history_keys[i].key; break; }
    }
    if (!req.restore) return WINUI_ERR_NOT_FOUND;
    int32_t rc=history_run(&req);
    if (rc!=WINUI_OK) return rc;
    history_forget();
    HWND prev = g_prev_fg_hwnd;
    if (g_cursor_hwnd && IsWindowVisible(g_cursor_hwnd)) {
        hide_spotlight_window_direct(g_cursor_hwnd, true);
    }
    if (do_paste && prev && IsWindow(prev)) {
        Sleep(55u);
        if (GetForegroundWindow()==prev) send_ctrl_v_paste();
    }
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

#include "start_menu.inc"

#include "file_index.inc"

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

#include "shell_icons.inc"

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

#include "native_panel.inc"
