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

    // All icon requests run on the UI thread. Balance the apartment at shutdown.
    if (!g_shell_com) g_shell_com = SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED));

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
