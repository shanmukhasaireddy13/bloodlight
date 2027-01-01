// Narrow C ABI for blood-winui native Windows integration:
// - System Tray (Shell_NotifyIconW + TaskbarCreated recovery + popup menu + balloon/toast)
// - DWM window chrome (Mica/Acrylic/MicaAlt, immersive dark mode, rounded corners, accent color)
// - Live TCP listener enumeration (GetExtendedTcpTable + process image name) & guarded kill
// - UTF-8 clipboard text write
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WINUI_OK              0
#define WINUI_EMPTY           1
#define WINUI_ERR_UNSUPPORTED (-1)
#define WINUI_ERR_INVALID_ARG (-2)
#define WINUI_ERR_FAILED      (-3)
#define WINUI_ERR_NOT_FOUND   (-4)
#define WINUI_ERR_ACCESS      (-5)
#define WINUI_ERR_HISTORY_OFF (-6)

// One panel per process. Calls and the window pump stay on the UI thread.
uint64_t blood_winui_panel_open(void);
int32_t blood_winui_panel_next(void);
uint64_t blood_winui_panel_read(uint8_t *out, size_t cap);
int32_t blood_winui_panel_begin(const uint8_t *query, size_t n, const uint8_t *lens, size_t ln,
                                uint32_t flags, uint32_t accent);
int32_t blood_winui_panel_icon(uint32_t id, const uint8_t *pixels, size_t len);
int32_t blood_winui_panel_row(int32_t top, uint32_t flags, const uint8_t *title, size_t tn,
                              const uint8_t *sub, size_t sn, const uint8_t *glyph, size_t gn,
                              uint32_t id);
int32_t blood_winui_panel_present(void);
int32_t blood_winui_panel_focus(void);
int32_t blood_winui_panel_close(void);

// Tray event kinds returned by blood_winui_tray_poll.
#define WINUI_TRAY_NONE         0u
#define WINUI_TRAY_LEFT_CLICK   1u
#define WINUI_TRAY_DOUBLE_CLICK 2u
#define WINUI_TRAY_RIGHT_CLICK  3u
#define WINUI_TRAY_MENU_ITEM    4u
#define WINUI_TRAY_BALLOON      5u
#define WINUI_TRAY_READDED      6u
#define WINUI_TRAY_HOTKEY       7u

// Tray menu item flags (newline-separated spec lines: "<id>\t<flags>\t<label>").
#define WINUI_MENU_SEPARATOR 1u
#define WINUI_MENU_CHECKED   2u
#define WINUI_MENU_DISABLED  4u

// DWM backdrop kinds (matches DWM_SYSTEMBACKDROP_TYPE).
#define WINUI_BACKDROP_AUTO     0u
#define WINUI_BACKDROP_NONE     1u
#define WINUI_BACKDROP_MICA     2u
#define WINUI_BACKDROP_ACRYLIC  3u
#define WINUI_BACKDROP_MICA_ALT 4u

// DWM corner preference (matches DWM_WINDOW_CORNER_PREFERENCE).
#define WINUI_CORNER_DEFAULT    0u
#define WINUI_CORNER_SHARP      1u
#define WINUI_CORNER_ROUND      2u
#define WINUI_CORNER_ROUND_SM   3u

// System tray API (single icon per process in v0.1).
int32_t blood_winui_tray_set_icon(const uint8_t *rgba, size_t rgba_len, uint32_t width, uint32_t height,
                                  const uint8_t *tooltip, size_t tooltip_len);
int32_t blood_winui_tray_set_tooltip(const uint8_t *tooltip, size_t tooltip_len);
int32_t blood_winui_tray_set_menu(const uint8_t *spec_utf8, size_t spec_len);
int32_t blood_winui_tray_notify(const uint8_t *title, size_t title_len,
                                const uint8_t *body, size_t body_len, uint32_t kind);
int32_t blood_winui_tray_poll(uint32_t *out_kind, uint32_t *out_item_id);
int32_t blood_winui_tray_register_hotkey(uint32_t id, uint32_t vk, uint32_t mods);
int32_t blood_winui_tray_remove(void);

// DWM window chrome & OS personalization.
// hwnd == 0 targets the calling process's active/first visible top-level window.
int32_t blood_winui_chrome_set_dark_mode(uint64_t hwnd, uint32_t dark);
int32_t blood_winui_chrome_set_backdrop(uint64_t hwnd, uint32_t backdrop);
int32_t blood_winui_chrome_set_corners(uint64_t hwnd, uint32_t corner_pref);
int32_t blood_winui_chrome_set_topmost(uint64_t hwnd, uint32_t topmost);
int32_t blood_winui_chrome_set_cursor(uint64_t hwnd, uint32_t cursor_kind);
int32_t blood_winui_chrome_system_is_dark(uint32_t *out_dark);
int32_t blood_winui_chrome_accent_rgb(uint32_t *out_rgb);
int32_t blood_winui_clipboard_set_text(const uint8_t *utf8, size_t len);
int32_t blood_winui_clipboard_history_list(uint8_t *out_buf, size_t out_cap, uint64_t *out_len);
int32_t blood_winui_clipboard_history_use(uint32_t id, uint32_t do_paste);
int32_t blood_winui_clipboard_history_clear(void);
int32_t blood_winui_clipboard_take_open_request(uint32_t *out_open);
int32_t blood_winui_window_register_clip_hotkey(uint64_t hwnd, uint32_t id, uint32_t vk, uint32_t mods);

// Spotlight launcher helpers:
// - Start Menu app index as UTF-8 TSV "<name>\t<path>\n"
// - Quick file search in Desktop / Downloads / Documents as UTF-8 TSV "<name>\t<path>\n"
// - Safe ShellExecuteW open (apps, files, folders, ms-settings:, https:// URLs)
// - Native floating panel visibility, Spotlight upper-center placement, and OS quick actions
int32_t blood_winui_apps_list(uint8_t *out_buf, size_t out_cap, uint64_t *out_len);
int32_t blood_winui_files_list(const uint8_t *query_utf8, size_t query_len,
                               uint8_t *out_buf, size_t out_cap, uint64_t *out_len);
int32_t blood_winui_shell_open(const uint8_t *target_utf8, size_t target_len);
int32_t blood_winui_window_set_visible(uint64_t hwnd, uint32_t visible);
int32_t blood_winui_window_center(uint64_t hwnd, int32_t width, int32_t height, uint32_t top_pct);
int32_t blood_winui_window_set_height(uint64_t hwnd, int32_t width, int32_t height);
int32_t blood_winui_window_set_cursor_zones(uint64_t hwnd, int32_t search_h_pt, int32_t list_top_pt,
                                            int32_t row_h_pt, uint32_t row_count);
int32_t blood_winui_window_get_hovered_row(int32_t *out_row);
int32_t blood_winui_window_take_visibility_event(uint64_t hwnd, uint32_t *out_visible, uint32_t *out_just_shown);
int32_t blood_winui_window_register_hotkey(uint64_t hwnd, uint32_t id, uint32_t vk, uint32_t mods,
                                           int32_t panel_w, int32_t panel_h);
int32_t blood_winui_window_trim_memory(void);
int32_t blood_winui_hide_console(void);
int32_t blood_winui_extract_icon_rgba(const uint8_t *path_utf8, size_t path_len, uint32_t size,
                                      uint8_t *out_rgba, size_t out_cap);
int32_t blood_winui_system_action(uint32_t action_id);

#ifdef __cplusplus
}
#endif
