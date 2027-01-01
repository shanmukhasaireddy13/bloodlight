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
