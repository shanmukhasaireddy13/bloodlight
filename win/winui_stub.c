// Portable C11 stub for non-Windows hosts so `blood check` / `blood test` pass on Linux & macOS.
#include "winui_abi.h"

int32_t blood_winui_tray_set_icon(const uint8_t *rgba, size_t rgba_len, uint32_t width, uint32_t height,
                                  const uint8_t *tooltip, size_t tooltip_len) {
    (void)rgba; (void)rgba_len; (void)width; (void)height; (void)tooltip; (void)tooltip_len;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_tray_set_tooltip(const uint8_t *tooltip, size_t tooltip_len) {
    (void)tooltip; (void)tooltip_len;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_tray_set_menu(const uint8_t *spec_utf8, size_t spec_len) {
    (void)spec_utf8; (void)spec_len;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_tray_notify(const uint8_t *title, size_t title_len,
                                const uint8_t *body, size_t body_len, uint32_t kind) {
    (void)title; (void)title_len; (void)body; (void)body_len; (void)kind;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_tray_poll(uint32_t *out_kind, uint32_t *out_item_id) {
    if (out_kind) *out_kind = WINUI_TRAY_NONE;
    if (out_item_id) *out_item_id = 0u;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_tray_register_hotkey(uint32_t id, uint32_t vk, uint32_t mods) {
    (void)id; (void)vk; (void)mods;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_tray_remove(void) {
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_chrome_set_dark_mode(uint64_t hwnd, uint32_t dark) {
    (void)hwnd; (void)dark;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_chrome_set_backdrop(uint64_t hwnd, uint32_t backdrop) {
    (void)hwnd; (void)backdrop;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_chrome_set_corners(uint64_t hwnd, uint32_t corner_pref) {
    (void)hwnd; (void)corner_pref;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_chrome_set_topmost(uint64_t hwnd, uint32_t topmost) {
    (void)hwnd; (void)topmost;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_chrome_set_cursor(uint64_t hwnd, uint32_t cursor_kind) {
    (void)hwnd; (void)cursor_kind;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_chrome_system_is_dark(uint32_t *out_dark) {
    if (out_dark) *out_dark = 1u;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_chrome_accent_rgb(uint32_t *out_rgb) {
    if (out_rgb) *out_rgb = 0x60CDFFu;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_clipboard_set_text(const uint8_t *utf8, size_t len) {
    (void)utf8; (void)len;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_clipboard_history_list(uint8_t *out_buf, size_t out_cap, uint64_t *out_len) {
    (void)out_buf; (void)out_cap;
    if (out_len) *out_len = 0u;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_clipboard_history_use(uint32_t id, uint32_t do_paste) {
    (void)id; (void)do_paste;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_clipboard_history_clear(void) {
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_clipboard_take_open_request(uint32_t *out_open) {
    if (out_open) *out_open = 0u;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_window_register_clip_hotkey(uint64_t hwnd, uint32_t id, uint32_t vk, uint32_t mods) {
    (void)hwnd; (void)id; (void)vk; (void)mods;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_apps_list(uint8_t *out_buf, size_t out_cap, uint64_t *out_len) {
    (void)out_buf; (void)out_cap;
    if (out_len) *out_len = 0u;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_files_list(const uint8_t *query_utf8, size_t query_len,
                               uint8_t *out_buf, size_t out_cap, uint64_t *out_len) {
    (void)query_utf8; (void)query_len; (void)out_buf; (void)out_cap;
    if (out_len) *out_len = 0u;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_shell_open(const uint8_t *target_utf8, size_t target_len) {
    (void)target_utf8; (void)target_len;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_window_set_visible(uint64_t hwnd, uint32_t visible) {
    (void)hwnd; (void)visible;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_window_center(uint64_t hwnd, int32_t width, int32_t height, uint32_t top_pct) {
    (void)hwnd; (void)width; (void)height; (void)top_pct;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_window_set_height(uint64_t hwnd, int32_t width, int32_t height) {
    (void)hwnd; (void)width; (void)height;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_window_set_cursor_zones(uint64_t hwnd, int32_t search_h_pt, int32_t list_top_pt,
                                            int32_t row_h_pt, uint32_t row_count) {
    (void)hwnd; (void)search_h_pt; (void)list_top_pt; (void)row_h_pt; (void)row_count;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_window_get_hovered_row(int32_t *out_row) {
    if (out_row) *out_row = -1;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_window_take_visibility_event(uint64_t hwnd, uint32_t *out_visible, uint32_t *out_just_shown) {
    (void)hwnd;
    if (out_visible) *out_visible = 1u;
    if (out_just_shown) *out_just_shown = 0u;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_window_register_hotkey(uint64_t hwnd, uint32_t id, uint32_t vk, uint32_t mods,
                                           int32_t panel_w, int32_t panel_h) {
    (void)hwnd; (void)id; (void)vk; (void)mods; (void)panel_w; (void)panel_h;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_window_trim_memory(void) {
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_hide_console(void) {
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_extract_icon_rgba(const uint8_t *path_utf8, size_t path_len, uint32_t size,
                                      uint8_t *out_rgba, size_t out_cap) {
    (void)path_utf8; (void)path_len; (void)size; (void)out_rgba; (void)out_cap;
    return WINUI_ERR_UNSUPPORTED;
}

int32_t blood_winui_system_action(uint32_t action_id) {
    (void)action_id;
    return WINUI_ERR_UNSUPPORTED;
}

uint64_t blood_winui_panel_open(void) { return 0; }
int32_t blood_winui_panel_next(void) { return 0; }
uint64_t blood_winui_panel_read(uint8_t *out, size_t cap) { (void)out; (void)cap; return 0; }
int32_t blood_winui_panel_begin(const uint8_t *q, size_t n, const uint8_t *l, size_t ln, uint32_t f, uint32_t a) {
    (void)q; (void)n; (void)l; (void)ln; (void)f; (void)a; return WINUI_ERR_UNSUPPORTED;
}
int32_t blood_winui_panel_icon(uint32_t id, const uint8_t *p, size_t n) {
    (void)id; (void)p; (void)n; return WINUI_ERR_UNSUPPORTED;
}
int32_t blood_winui_panel_row(int32_t y, uint32_t f, const uint8_t *t, size_t tn, const uint8_t *s,
                             size_t sn, const uint8_t *g, size_t gn, uint32_t id) {
    (void)y; (void)f; (void)t; (void)tn; (void)s; (void)sn; (void)g; (void)gn; (void)id;
    return WINUI_ERR_UNSUPPORTED;
}
int32_t blood_winui_panel_present(void) { return WINUI_ERR_UNSUPPORTED; }
int32_t blood_winui_panel_focus(void) { return WINUI_ERR_UNSUPPORTED; }
int32_t blood_winui_panel_close(void) { return WINUI_ERR_UNSUPPORTED; }
