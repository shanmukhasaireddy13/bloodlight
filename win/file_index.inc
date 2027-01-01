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
        if (ncap > WINUI_MAX_INDEXED_FILES) ncap = WINUI_MAX_INDEXED_FILES;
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
        if (ncap > WINUI_MAX_BFS_QUEUE) ncap = WINUI_MAX_BFS_QUEUE;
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

// Shrink only once, off the search thread. Keep the original allocation on failure.
static void compact_arena(StrArena *arena) {
    if (!arena->len || arena->cap - arena->len < 65536u) return;
    char *data = (char *)realloc(arena->data, arena->len);
    if (data) {
        arena->data = data;
        arena->cap = arena->len;
    }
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
        free(cur.path);
        if (published_shallow && (tmp.items_len - last_publish) >= 35000u) {
            fidx_publish_clone(&tmp);
            last_publish = tmp.items_len;
        }
    }

    for (size_t i = qhead; i < qtail; i++) free(q[i].path);
    free(q);

    compact_arena(&tmp.dir_arena);
    compact_arena(&tmp.name_arena);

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

    // Serialize directly into caller storage. Keep counting on overflow so the
    // caller can retry without ever consuming a partial row.
    size_t used = 0;
    for (size_t i = 0; i < ntop; i++) {
        const IndexedFile *f = &g_fidx.items[top[i].idx];
        const IndexedDir *d = &g_fidx.dirs[f->dir_id];
        const char *nm = g_fidx.name_arena.data + f->name_off;
        size_t row = 2u * f->name_len + d->path_len + 3u;
        if (out_buf && used + row <= out_cap) {
            uint8_t *p = out_buf + used;
            memcpy(p, nm, f->name_len);
            p += f->name_len;
            *p++ = '\t';
            memcpy(p, g_fidx.dir_arena.data + d->path_off, d->path_len);
            p += d->path_len;
            *p++ = '\\';
            memcpy(p, nm, f->name_len);
            p[f->name_len] = '\n';
        }
        used += row;
    }
    LeaveCriticalSection(&g_fidx_cs);
    free(qlow);
    *out_len = used;
    if (used && (!out_buf || used > out_cap)) return WINUI_EMPTY;
    return WINUI_OK;
}
