/* PurePaste 2.6.3 - Ctrl+C+C 清理纯文本 + Win+V 剪贴板历史.
   简约大气, 照系统 Win+V: 浅灰白底, 白卡片, 同一列表
   最近在上, 已固定在下, 实心图钉区分. Text only, native C+Win32. */
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <string.h>
#include <wchar.h>
#include <stdlib.h>
#include <time.h>
#include <strsafe.h>
#include <commctrl.h>
#include <gdiplus.h>
#include "clean.h"

#define WM_TRAYICON  (WM_APP + 1)
#define WM_SHOWPOPUP (WM_APP + 2)
#define WM_DOCLEAN   (WM_APP + 3)
#define WM_CLOSEPOPUP (WM_APP + 4)
#define TIMER_CLEAN  1
#define TIMER_ANIM   2
#define TIMER_HOOK   3
#define TIMER_WATCH  4
#define POPUP_GUARD_MS 250
#define DOUBLE_MS    900
#define ID_TRAY      1
#define ID_HOTKEY    1
#define IDM_OPEN     1001
#define IDM_TAKEOVER 1002
#define IDM_AUTOSTART 1003
#define IDM_CLEAR    1004
#define IDM_ABOUT    1005
#define IDM_EXIT     1006
#define IDC_SEARCH   2001
#define IDC_LIST     2002
#define IDC_PIN      2003
#define IDC_DEL      2004
#define IDC_CLEARBTN 2005
#define IDC_CLEARPIN 2006
#define MAX_UNPINNED 100
#define MAX_TOTAL    300
#define MAX_TEXT     (64 * 1024)
#define PANEL_BG RGB(247,248,250)
#define CARD_BG RGB(255,255,255)
#define CARD_BORDER RGB(229,231,235)
#define ACCENT RGB(37,99,235)
#define INK RGB(28,28,30)
#define INK2 RGB(110,114,120)

typedef struct { wchar_t *text; int pinned; int cleaned; long long ts; int kind; void *dib; DWORD dib_len; HBITMAP thumb; } Item; /* kind 0 text 1 image 2 file */
static Item *g_items = NULL;
static int g_count = 0, g_cap = 0;
static HWND g_hwnd, g_search, g_list;
static HWND g_btn_del, g_btn_clear;
static HINSTANCE g_inst;
static NOTIFYICONDATAW g_nid;
static HHOOK g_hook, g_mouse_hook;
static int g_takeover = 1, g_win_down = 0, g_suppress_v_up = 0;
static ULONGLONG g_popup_shown_at = 0, g_last_toggle_at = 0;
static HWND g_prev_fg = NULL;
static DWORD g_last_seq = 0;
static int g_self_write = 0;
static wchar_t *g_self_text = NULL;
static UINT g_fmt_exclude = 0, g_fmt_caninclude = 0, g_fmt_ignore = 0;
static HFONT g_font, g_font_small, g_font_title, g_font_icon, g_font_card;
static int g_hover = -1;
static int g_popup_x = 0, g_popup_y = 0, g_fading_out = 0;
static int g_popup_had_focus = 0;
static ULONGLONG g_anim_start = 0;
static int g_anim_dur = 0, g_anim_from_a = 255, g_anim_to_a = 255, g_anim_from_dy = 0;
static double g_hover_t = 0;
static ULONGLONG g_hover_start = 0;
static int g_anim_enabled = 1;
static int *g_view = NULL, g_view_count = 0, g_view_cap = 0;
static WNDPROC g_list_old = NULL;
static int g_clean_enabled = 1, g_notify = 1;
static ULONGLONG g_last_copy = 0;
static int g_c_down = 0, g_ctrl_down = 0, g_clean_tries = 0;

static const wchar_t *REG_KEY = L"Software\\CopyPlusPlusLite";
static const wchar_t *RUN_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t *RUN_NAME = L"CopyPlusPlusLite";
static const wchar_t *APPROVED_KEY =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";

static COLORREF blend(COLORREF a, COLORREF b, double t) {
    if (t < 0) t = 0; if (t > 1) t = 1;
    return RGB((int)(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t),
               (int)(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t),
               (int)(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t));
}
static double ease_out(double t) { double u = 1 - t; return 1 - u * u * u; }
static wchar_t *wcsdup2(const wchar_t *s) {
    size_t n = wcslen(s) + 1;
    wchar_t *p = (wchar_t *)malloc(n * sizeof(wchar_t));
    if (p) memcpy(p, s, n * sizeof(wchar_t));
    return p;
}
static DWORD reg_get(const wchar_t *name, DWORD def) {
    DWORD v = def, sz = sizeof(v), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, REG_KEY, name, RRF_RT_REG_DWORD,
                     &type, &v, &sz) != ERROR_SUCCESS) return def;
    return v;
}
static void reg_set(const wchar_t *name, DWORD v) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_KEY, 0, NULL, 0,
                        KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&v, sizeof(v));
        RegCloseKey(k);
    }
}
static void tray_tip(const wchar_t *title, const wchar_t *text) {
    g_nid.uFlags = NIF_INFO;
    lstrcpynW(g_nid.szInfoTitle, title, ARRAYSIZE(g_nid.szInfoTitle));
    lstrcpynW(g_nid.szInfo, text, ARRAYSIZE(g_nid.szInfo));
    g_nid.dwInfoFlags = NIIF_INFO;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
}

/* data always in %APPDATA%\CopyPlusPlusLite, never next to exe */
static void exe_dir(wchar_t *out, size_t cap) {
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (n && n < MAX_PATH) {
        wchar_t *slash = wcsrchr(path, L'\\');
        if (slash) { *slash = 0; lstrcpynW(out, path, (int)cap); return; }
    }
    out[0] = 0;
}
static void data_dir(wchar_t *out, size_t cap) {
    wchar_t appdata[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appdata))) {
        StringCchPrintfW(out, cap, L"%s\\CopyPlusPlusLite", appdata);
        CreateDirectoryW(out, NULL); return;
    }
    wchar_t tmp[MAX_PATH];
    if (GetTempPathW(MAX_PATH, tmp)) {
        StringCchPrintfW(out, cap, L"%sCopyPlusPlusLite", tmp);
        CreateDirectoryW(out, NULL); return;
    }
    lstrcpynW(out, L".", (int)cap);
}
static void migrate_one(const wchar_t *name) {
    wchar_t edir[MAX_PATH], ddir[MAX_PATH], src[MAX_PATH], dst[MAX_PATH];
    exe_dir(edir, MAX_PATH); if (!edir[0]) return;
    data_dir(ddir, MAX_PATH);
    if (lstrcmpiW(edir, ddir) == 0) return;
    StringCchPrintfW(src, MAX_PATH, L"%s\\%s", edir, name);
    StringCchPrintfW(dst, MAX_PATH, L"%s\\%s", ddir, name);
    WIN32_FILE_ATTRIBUTE_DATA sa, da;
    if (!GetFileAttributesExW(src, GetFileExInfoStandard, &sa)) return;
    if (GetFileAttributesExW(dst, GetFileExInfoStandard, &da) &&
        CompareFileTime(&sa.ftLastWriteTime, &da.ftLastWriteTime) <= 0) {
        DeleteFileW(src); return;
    }
    if (CopyFileW(src, dst, FALSE)) DeleteFileW(src);
}
static void migrate_legacy_data(void) {
    migrate_one(L"pinned.dat"); migrate_one(L"pinned.dat.bak");
    migrate_one(L"pinned.dat.tmp"); migrate_one(L"history.dat");
    migrate_one(L"history.dat.bak"); migrate_one(L"history.dat.tmp");
}
static int write_all(HANDLE h, const void *buf, DWORD len) {
    DWORD wr = 0;
    return WriteFile(h, buf, len, &wr, NULL) && wr == len;
}
static int save_file(const wchar_t *name, int pinned) {
    wchar_t dir[MAX_PATH], path[MAX_PATH], tmp[MAX_PATH], bak[MAX_PATH];
    data_dir(dir, MAX_PATH);
    if (FAILED(StringCchPrintfW(path, MAX_PATH, L"%s\\%s", dir, name))) return 0;
    if (FAILED(StringCchPrintfW(tmp, MAX_PATH, L"%s.tmp", path))) return 0;
    if (FAILED(StringCchPrintfW(bak, MAX_PATH, L"%s.bak", path))) return 0;
    HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int cnt = 0, ok = 1;
    for (int i = 0; i < g_count; i++)
        if (g_items[i].pinned == pinned && g_items[i].text) cnt++;
    ok = ok && write_all(h, "CHL4", 4);
    ok = ok && write_all(h, &cnt, 4);
    for (int i = 0; ok && i < g_count; i++) {
        if (g_items[i].pinned != pinned || !g_items[i].text) continue;
        DWORD len = (DWORD)wcslen(g_items[i].text);
        DWORD flags = (g_items[i].cleaned ? 1u : 0u) | ((DWORD)g_items[i].kind << 8);
        DWORD dl = (g_items[i].kind && pinned && g_items[i].dib) ? g_items[i].dib_len : 0;
        ok = ok && write_all(h, &len, 4);
        ok = ok && write_all(h, &flags, 4);
        ok = ok && write_all(h, &g_items[i].ts, 8);
        ok = ok && write_all(h, g_items[i].text, len * sizeof(wchar_t));
        ok = ok && write_all(h, &dl, 4);
        if (dl) ok = ok && write_all(h, g_items[i].dib, dl);
    }
    if (ok) ok = FlushFileBuffers(h) != 0;
    CloseHandle(h);
    if (!ok) { DeleteFileW(tmp); return 0; }
    CopyFileW(path, bak, FALSE);
    return MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING |
                       MOVEFILE_WRITE_THROUGH) != 0;
}
static void save_all_real(void) { save_file(L"pinned.dat", 1); save_file(L"history.dat", 0); }
static void save_all(void) { if (g_hwnd) SetTimer(g_hwnd, 97, 2000, NULL); else save_all_real(); }
static int items_reserve(int need) {
    if (need <= g_cap) return 1;
    int nc = g_cap ? g_cap * 2 : 64;
    while (nc < need) nc *= 2;
    Item *p = (Item *)realloc(g_items, nc * sizeof(Item));
    if (!p) return 0;
    g_items = p; g_cap = nc; return 1;
}
static void item_dispose(Item *it) {
    free(it->text); free(it->dib);
    if (it->thumb) DeleteObject(it->thumb);
    memset(it, 0, sizeof(*it));
}
static void load_file(const wchar_t *name, int pinned) {
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    data_dir(dir, MAX_PATH);
    StringCchPrintfW(path, MAX_PATH, L"%s\\%s", dir, name);
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD rd; char magic[4]; int cnt = 0, is_v2 = 0, is_v3 = 0, is_v4 = 0;
    if (ReadFile(h, magic, 4, &rd, NULL) && rd == 4 &&
        (memcmp(magic, "CHL1", 4) == 0 || (is_v2 = memcmp(magic, "CHL2", 4) == 0) || (is_v3 = memcmp(magic, "CHL3", 4) == 0) || (is_v4 = memcmp(magic, "CHL4", 4) == 0)) &&
        ReadFile(h, &cnt, 4, &rd, NULL) && rd == 4 && cnt >= 0 && cnt < 10000) {
        for (int i = 0; i < cnt; i++) {
            DWORD len = 0, flags = 0;
            if (!ReadFile(h, &len, 4, &rd, NULL) || rd != 4 || len > MAX_TEXT) break;
            long long ts = 0;
            if ((is_v2 || is_v3 || is_v4) && (!ReadFile(h, &flags, 4, &rd, NULL) || rd != 4)) break;
            if ((is_v3 || is_v4) && (!ReadFile(h, &ts, 8, &rd, NULL) || rd != 8)) break;
            wchar_t *buf = (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
            if (!buf) break;
            if (!ReadFile(h, buf, len * sizeof(wchar_t), &rd, NULL) ||
                rd != len * sizeof(wchar_t)) { free(buf); break; }
            buf[len] = 0;
            void *dib = NULL; DWORD dl = 0;
            if (is_v4) {
                if (!ReadFile(h, &dl, 4, &rd, NULL) || rd != 4) { free(buf); break; }
                if (dl > 64u * 1024u * 1024u) { free(buf); break; }
                if (dl) { dib = malloc(dl);
                    if (!dib || !ReadFile(h, dib, dl, &rd, NULL) || rd != dl) { free(dib); free(buf); break; } }
            }
            if (!items_reserve(g_count + 1)) { free(buf); free(dib); break; }
            g_items[g_count].text = buf;
            g_items[g_count].pinned = pinned;
            g_items[g_count].cleaned = (flags & 1u) ? 1 : 0;
            g_items[g_count].ts = ts;
            g_items[g_count].kind = is_v4 ? (int)((flags >> 8) & 0xff) : 0;
            if (g_items[g_count].kind > 2 || (g_items[g_count].kind && !dib)) { free(buf); free(dib); continue; }
            if (!pinned && g_items[g_count].kind) { free(buf); free(dib); continue; }
            g_items[g_count].dib = dib; g_items[g_count].dib_len = dl;
            g_items[g_count].thumb = NULL;
            if (g_items[g_count].kind == 1 && dib && dl >= sizeof(BITMAPINFOHEADER)) {
                BITMAPINFO *bi = (BITMAPINFO *)dib; HDC dc = GetDC(NULL);
                g_items[g_count].thumb = CreateDIBitmap(dc, &bi->bmiHeader, CBM_INIT,
                    (BYTE *)dib + sizeof(BITMAPINFOHEADER) +
                    (bi->bmiHeader.biBitCount <= 8 ? (1 << bi->bmiHeader.biBitCount) * 4 : 0), bi, DIB_RGB_COLORS);
                ReleaseDC(NULL, dc);
            }
            g_count++;
        }
    }
    CloseHandle(h);
}
static int find_item(const wchar_t *text) {
    for (int i = 0; i < g_count; i++)
        if (g_items[i].text && wcscmp(g_items[i].text, text) == 0) return i;
    return -1;
}
static void remove_at(int idx) {
    item_dispose(&g_items[idx]);
    memmove(&g_items[idx], &g_items[idx + 1], (g_count - idx - 1) * sizeof(Item));
    g_count--;
}
static void trim_unpinned(void) {
    int unpinned = 0;
    for (int i = 0; i < g_count; i++) if (!g_items[i].pinned) unpinned++;
    for (int i = g_count - 1; i >= 0 && unpinned > MAX_UNPINNED; i--) {
        if (g_items[i].pinned) continue;
        remove_at(i); unpinned--;
    }
    while (g_count > MAX_TOTAL) {
        int idx = -1;
        for (int i = g_count - 1; i >= 0; i--)
            if (!g_items[i].pinned) { idx = i; break; }
        if (idx < 0) break;
        remove_at(idx);
    }
}
/* storage order: pinned first internally; view shows recent, then pinned */
static int insert_front_of_group(Item it) {
    int pos = 0;
    if (!it.pinned) while (pos < g_count && g_items[pos].pinned) pos++;
    if (!items_reserve(g_count + 1)) return 0;
    memmove(&g_items[pos + 1], &g_items[pos], (g_count - pos) * sizeof(Item));
    g_items[pos] = it; g_count++; return 1;
}
static void add_text(const wchar_t *text, int cleaned) {
    if (!text || !*text) return;
    int idx = find_item(text); Item it; memset(&it, 0, sizeof(it));
    if (idx >= 0) {
        it = g_items[idx]; if (cleaned) it.cleaned = 1; it.ts = (long long)time(NULL);
        memmove(&g_items[idx], &g_items[idx + 1], (g_count - idx - 1) * sizeof(Item));
        g_count--;
    } else {
        it.text = wcsdup2(text); it.pinned = 0; it.cleaned = cleaned; it.ts = (long long)time(NULL);
        if (!it.text) return;
    }
    if (!insert_front_of_group(it)) { item_dispose(&it); return; }
    trim_unpinned(); save_all();
}
static void delete_item(int idx) {
    if (idx < 0 || idx >= g_count) return;
    remove_at(idx); save_all();
}
static void toggle_pin(int idx) {
    if (idx < 0 || idx >= g_count) return;
    Item it = g_items[idx];
    memmove(&g_items[idx], &g_items[idx + 1], (g_count - idx - 1) * sizeof(Item));
    g_count--; it.pinned = !it.pinned;
    if (!insert_front_of_group(it)) { item_dispose(&it); return; }
    save_all();
}
static void clear_group(int pinned) {
    int w = 0;
    for (int i = 0; i < g_count; i++) {
        if (g_items[i].pinned != pinned) g_items[w++] = g_items[i];
        else item_dispose(&g_items[i]);
    }
    g_count = w; save_all();
}

/* ---------- clipboard ---------- */
void refresh_list(void);
static int open_clip_retry(HWND hwnd) {
    if (OpenClipboard(hwnd)) return 1;
    return 0;
}
static int clipboard_excluded(void) {
    if (g_fmt_exclude && IsClipboardFormatAvailable(g_fmt_exclude)) return 1;
    if (g_fmt_ignore && IsClipboardFormatAvailable(g_fmt_ignore)) return 1;
    if (g_fmt_caninclude && IsClipboardFormatAvailable(g_fmt_caninclude)) {
        HANDLE h = GetClipboardData(g_fmt_caninclude);
        if (h) {
            DWORD *v = (DWORD *)GlobalLock(h);
            int zero = v && *v == 0;
            if (v) GlobalUnlock(h);
            if (zero) return 1;
        }
    }
    return 0;
}
static void add_media(int kind, const wchar_t *label, void *dib, DWORD dib_len, HBITMAP thumb) {
    Item it; memset(&it, 0, sizeof(it));
    it.text = wcsdup2(label); it.kind = kind; it.dib = dib; it.dib_len = dib_len;
    it.thumb = thumb; it.ts = (long long)time(NULL);
    if (!it.text) { free(dib); if (thumb) DeleteObject(thumb); return; }
    if (!insert_front_of_group(it)) { item_dispose(&it); return; }
    trim_unpinned(); save_all();
    if (IsWindowVisible(g_hwnd)) refresh_list();
}
static void on_clipboard_update_real(void);
static DWORD g_pending_seq = 0;
static HWND g_paste_target = NULL;
static void on_clipboard_update(void) {
    DWORD seq = GetClipboardSequenceNumber();
    if (seq == g_last_seq || seq == g_pending_seq) return;
    g_pending_seq = seq;
    SetTimer(g_hwnd, 98, 150, NULL);
}
static void on_clipboard_update_real(void) {
    DWORD seq = GetClipboardSequenceNumber();
    if (seq == g_last_seq) return;
    g_last_seq = seq;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) &&
        !IsClipboardFormatAvailable(CF_DIB) &&
        !IsClipboardFormatAvailable(CF_HDROP)) return;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) ||
        IsClipboardFormatAvailable(CF_HDROP) ||
        (IsClipboardFormatAvailable(CF_DIB) &&
         !IsClipboardFormatAvailable(RegisterClipboardFormatW(L"Rich Text Format")))) {
        if (!open_clip_retry(g_hwnd)) return;
        if (IsClipboardFormatAvailable(CF_HDROP)) {
            HDROP hd = (HDROP)GetClipboardData(CF_HDROP);
            if (hd) {
                UINT n = DragQueryFileW(hd, 0xFFFFFFFF, NULL, 0);
                wchar_t first[MAX_PATH] = L"";
                if (n) DragQueryFileW(hd, 0, first, MAX_PATH);
                size_t bytes = GlobalSize(hd);
                void *copy = bytes ? malloc(bytes) : NULL;
                void *lk = GlobalLock(hd); if (copy && lk && bytes) { memcpy(copy, lk, bytes); GlobalUnlock(hd);
                    wchar_t label[MAX_PATH + 32];
                    const wchar_t *base = wcsrchr(first, L'\\');
                    StringCchPrintfW(label, MAX_PATH + 32, L"%s%s", base ? base + 1 : first,
                                     n > 1 ? L" 等文件" : L"");
                    /* store full first path in text for icon, label via base */
                    CloseClipboard();
                    add_media(2, first, copy, (DWORD)bytes, NULL);
                    return;
                }
                if (lk) GlobalUnlock(hd); free(copy);
            }
        }
        if (IsClipboardFormatAvailable(CF_DIB)) {
            HANDLE h = GetClipboardData(CF_DIB);
            if (h) {
                size_t bytes = GlobalSize(h);
                void *copy = bytes ? malloc(bytes) : NULL;
                HBITMAP thumb = NULL;
                void *lk2 = GlobalLock(h); if (copy && lk2 && bytes >= sizeof(BITMAPINFOHEADER)) { memcpy(copy, lk2, bytes); GlobalUnlock(h);
                    BITMAPINFO *bi = (BITMAPINFO *)copy;
                    HDC dc = GetDC(NULL);
                    thumb = CreateDIBitmap(dc, &bi->bmiHeader, CBM_INIT,
                        (BYTE *)copy + sizeof(BITMAPINFOHEADER) +
                        (bi->bmiHeader.biBitCount <= 8 ? (1 << bi->bmiHeader.biBitCount) * 4 : 0),
                        bi, DIB_RGB_COLORS);
                    ReleaseDC(NULL, dc);
                    CloseClipboard();
                    add_media(1, L"图片", copy, (DWORD)bytes, thumb);
                    return;
                }
                if (lk2) GlobalUnlock(h); free(copy);
            }
        }
        CloseClipboard();
        if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return;
    }
    if (!open_clip_retry(g_hwnd)) return;
    wchar_t *copy = NULL;
    if (1) {
        HANDLE h = GetClipboardData(CF_UNICODETEXT);
        if (h) {
            const wchar_t *src = (const wchar_t *)GlobalLock(h);
            size_t cap = GlobalSize(h) / sizeof(wchar_t);
            size_t slen = 0; while (src && slen < cap && src[slen]) slen++;
            if (src && slen && slen < cap && slen <= MAX_TEXT) copy = wcsdup2(src);
            if (src) GlobalUnlock(h);
        }
    }
    CloseClipboard();
    if (!copy) return;
    if (g_self_write && g_self_text && wcscmp(copy, g_self_text) == 0) {
        free(copy); return;
    }
    add_text(copy, 0); free(copy);
    if (IsWindowVisible(g_hwnd)) refresh_list();
}
static int set_clipboard_text(const wchar_t *text) {
    if (!open_clip_retry(g_hwnd)) return 0;
    size_t bytes = (wcslen(text) + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    int ok = 0;
    if (mem) {
        void *dst = GlobalLock(mem);
        if (dst) { memcpy(dst, text, bytes); GlobalUnlock(mem);
            EmptyClipboard();
            if (SetClipboardData(CF_UNICODETEXT, mem)) ok = 1; else GlobalFree(mem);
        } else GlobalFree(mem);
    }
    CloseClipboard();
    if (ok) {
        free(g_self_text); g_self_text = wcsdup2(text);
        g_self_write = 1; g_last_seq = GetClipboardSequenceNumber();
    }
    return ok;
}
static int do_clean(void) {
    if (!g_clean_enabled) return 1;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return 0;
    if (!OpenClipboard(g_hwnd)) return 0;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    wchar_t *cleaned = NULL;
    if (h) {
        const wchar_t *src = (const wchar_t *)GlobalLock(h);
        if (src) { cleaned = cl_clean_text(src, L"\r\n"); GlobalUnlock(h); }
    }
    int done = 0;
    if (cleaned) {
        size_t bytes = (wcslen(cleaned) + 1) * sizeof(wchar_t);
        HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (mem) {
            void *dst = GlobalLock(mem);
            if (dst) { memcpy(dst, cleaned, bytes); GlobalUnlock(mem);
                EmptyClipboard(); /* drop every other format: pure text only */
                if (SetClipboardData(CF_UNICODETEXT, mem)) done = 1;
                else GlobalFree(mem);
            } else GlobalFree(mem);
        }
    }
    CloseClipboard();
    if (done && cleaned && *cleaned) {
        free(g_self_text); g_self_text = wcsdup2(cleaned);
        g_self_write = 1; g_last_seq = GetClipboardSequenceNumber();
        add_text(cleaned, 1);
        if (IsWindowVisible(g_hwnd)) refresh_list();
    }
    free(cleaned);
    if (done && g_notify)
        tray_tip(L"PurePaste", L"已清除所有格式，只保留纯文字，粘贴即可");
    return done;
}

/* ---------- autostart ---------- */
static int autostart_get(void) {
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_NAME,
                        RRF_RT_REG_SZ, NULL, NULL, NULL) == ERROR_SUCCESS;
}
static int autostart_set(int on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &k)
        != ERROR_SUCCESS) return 0;
    LONG rc;
    if (on) {
        wchar_t path[MAX_PATH + 2];
        DWORD n = GetModuleFileNameW(NULL, path + 1, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) { RegCloseKey(k); return 0; }
        path[0] = L'"'; path[n + 1] = L'"'; path[n + 2] = 0;
        rc = RegSetValueExW(k, RUN_NAME, 0, REG_SZ, (const BYTE *)path,
                            (DWORD)((n + 3) * sizeof(wchar_t)));
        if (rc == ERROR_SUCCESS) {
            HKEY a;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, APPROVED_KEY, 0,
                              KEY_SET_VALUE, &a) == ERROR_SUCCESS) {
                RegDeleteValueW(a, RUN_NAME); RegCloseKey(a);
            }
        }
    } else {
        rc = RegDeleteValueW(k, RUN_NAME);
        if (rc == ERROR_FILE_NOT_FOUND) rc = ERROR_SUCCESS;
    }
    RegCloseKey(k);
    return rc == ERROR_SUCCESS && autostart_get() == (on ? 1 : 0);
}
static int running_from_temp(void) {
    wchar_t path[MAX_PATH], temp[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);
    DWORD t = GetTempPathW(MAX_PATH, temp);
    if (!n || n >= MAX_PATH || !t || t >= MAX_PATH) return 0;
    return _wcsnicmp(path, temp, t) == 0;
}

/* ---------- view: one list, recent first, pinned below ---------- */
static void view_push(int v) {
    if (g_view_count >= g_view_cap) {
        g_view_cap = g_view_cap ? g_view_cap * 2 : 64;
        g_view = (int *)realloc(g_view, g_view_cap * sizeof(int));
    }
    g_view[g_view_count++] = v;
}
static int contains_ci(const wchar_t *hay, const wchar_t *needle) {
    if (!*needle) return 1;
    size_t nl = wcslen(needle);
    for (const wchar_t *p = hay; *p; p++)
        if (_wcsnicmp(p, needle, nl) == 0) return 1;
    return 0;
}
void refresh_list(void) {
    wchar_t query[256]; GetWindowTextW(g_search, query, 256);
    int sel_item = -99;
    int sel = g_list ? (int)SendMessageW(g_list, LB_GETCURSEL, 0, 0) : -1;
    if (sel >= 0 && sel < g_view_count) sel_item = g_view[sel];
    g_view_count = 0;
    for (int pass = 0; pass < 2; pass++) {
        int header_done = 0;
        for (int i = 0; i < g_count; i++) {
            if (!contains_ci(g_items[i].text, query)) continue;
            if ((pass == 1) == (g_items[i].pinned != 0)) {
                header_done = 1; (void)header_done;
                view_push(i);
            }
        }
    }
    if (g_view_count == 0) view_push(-3);
    if (!g_list) return;
    SendMessageW(g_list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_list, LB_RESETCONTENT, 0, 0);
    for (int i = 0; i < g_view_count; i++)
        SendMessageW(g_list, LB_ADDSTRING, 0, (LPARAM)L"");
    SendMessageW(g_list, WM_SETREDRAW, TRUE, 0);
    int placed = 0;
    for (int i = 0; i < g_view_count && !placed; i++)
        if (g_view[i] == sel_item && sel_item >= 0) {
            SendMessageW(g_list, LB_SETCURSEL, i, 0); placed = 1;
        }
    if (!placed)
        for (int i = 0; i < g_view_count && !placed; i++)
            if (g_view[i] >= 0) {
                SendMessageW(g_list, LB_SETCURSEL, i, 0); placed = 1;
            }
    InvalidateRect(g_list, NULL, TRUE);
    InvalidateRect(g_hwnd, NULL, FALSE);
}
static int selected_item(void) {
    int sel = (int)SendMessageW(g_list, LB_GETCURSEL, 0, 0);
    if (sel < 0 || sel >= g_view_count) return -1;
    return g_view[sel];
}
static void select_row(int row) {
    SendMessageW(g_list, LB_SETCURSEL, row, 0);
    int top = (int)SendMessageW(g_list, LB_GETTOPINDEX, 0, 0);
    if (row < top) SendMessageW(g_list, LB_SETTOPINDEX, row, 0);
    else if (row > top + 4) SendMessageW(g_list, LB_SETTOPINDEX, row - 4, 0);
    InvalidateRect(g_list, NULL, FALSE);
}
static void move_sel(int dir) {
    int sel = (int)SendMessageW(g_list, LB_GETCURSEL, 0, 0);
    for (int i = sel + dir; i >= 0 && i < g_view_count; i += dir)
        if (g_view[i] >= 0) { select_row(i); return; }
}
static void jump_sel(int to_end) {
    if (to_end) {
        for (int i = g_view_count - 1; i >= 0; i--)
            if (g_view[i] >= 0) { select_row(i); return; }
    } else {
        for (int i = 0; i < g_view_count; i++)
            if (g_view[i] >= 0) { select_row(i); return; }
    }
}

static void hide_popup(void);
static void hide_popup_now(void);
static void paste_item(int idx) {
    if (idx < 0 || idx >= g_count) return;
    if (!g_items[idx].text) return;
    wchar_t *text = wcsdup2(g_items[idx].text);
    int kind = g_items[idx].kind;
    void *dib = NULL; DWORD dib_len = g_items[idx].dib_len;
    if (kind && g_items[idx].dib && dib_len) { dib = malloc(dib_len); if (dib) memcpy(dib, g_items[idx].dib, dib_len); }
    HWND target = g_prev_fg;
    hide_popup_now();
    if (!text) { free(dib); return; }
    int clip_ok;
    if (kind && dib) {
        clip_ok = 0;
        if (open_clip_retry(g_hwnd)) {
            HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, dib_len);
            void *dst = mem ? GlobalLock(mem) : NULL; if (dst) { memcpy(dst, dib, dib_len); GlobalUnlock(mem);
                EmptyClipboard();
                if (SetClipboardData(kind == 1 ? CF_DIB : CF_HDROP, mem)) clip_ok = 1;
                else GlobalFree(mem); }
            CloseClipboard();
            g_self_write = 1; g_last_seq = GetClipboardSequenceNumber();
        }
        free(dib);
    } else clip_ok = set_clipboard_text(text);
    if (!clip_ok) {
        tray_tip(L"PurePaste", L"复制失败，请再试一次");
        free(text); return;
    }
    free(text);
    g_paste_target = target;
    if (target && IsWindow(target)) { BringWindowToTop(target); SetForegroundWindow(target); }
    SetTimer(g_hwnd, 96, 80, NULL);
}

/* ---------- popup: fade only, no slide ---------- */
static void anim_timer_start(void) { SetTimer(g_hwnd, TIMER_ANIM, 16, NULL); }
static void set_alpha(int a) {
    if (a < 0) a = 0; if (a > 255) a = 255;
    SetLayeredWindowAttributes(g_hwnd, 0, (BYTE)a, LWA_ALPHA);
}
static LRESULT CALLBACK mouse_proc(int code, WPARAM wp, LPARAM lp);
/* Windows can silently drop a low-level hook (timeout); reinstalling is
   cheap, so refresh the mouse hook on every show and on the hook timer.
   Without it, click-outside-to-close stops working while the popup,
   if it never became the foreground window, gets no WM_ACTIVATE either. */
static void reinstall_mouse_hook(void) {
    if (g_mouse_hook) UnhookWindowsHookEx(g_mouse_hook);
    g_mouse_hook = SetWindowsHookExW(WH_MOUSE_LL, mouse_proc, g_inst, 0);
}
static void hide_popup(void) {
    if (!IsWindowVisible(g_hwnd) || g_fading_out) return;
    if (!g_anim_enabled) { hide_popup_now(); return; }
    g_fading_out = 1;
    g_anim_start = GetTickCount64(); g_anim_dur = 120;
    g_anim_from_a = 255; g_anim_to_a = 0;
    anim_timer_start();
}
static void hide_popup_now(void) {
    g_fading_out = 0; g_anim_dur = 0; g_popup_had_focus = 0;
    KillTimer(g_hwnd, TIMER_WATCH);
    ShowWindow(g_hwnd, SW_HIDE); set_alpha(255);
    if (g_mouse_hook) { UnhookWindowsHookEx(g_mouse_hook); g_mouse_hook = NULL; }
}
/* Watchdog while the popup is up: close on focus loss even if the
   deactivate message was missed, and close on an outside mouse press
   even if the mouse hook was dropped or the popup never got focus
   (then no WM_ACTIVATE transition ever fires). The guard period after
   showing prevents the opening click / activation race from flashing
   it shut; after that, an outside press always closes, no paste. */
static void popup_watch_tick(void) {
    if (!IsWindowVisible(g_hwnd) || g_fading_out) {
        KillTimer(g_hwnd, TIMER_WATCH); return;
    }
    if (GetTickCount64() - g_popup_shown_at < 350) return;
    HWND fg = GetForegroundWindow();
    if (fg == g_hwnd || (fg && (IsChild(g_hwnd, fg) ||
                                GetWindow(fg, GW_OWNER) == g_hwnd))) {
        g_popup_had_focus = 1; return;
    }
    if (g_popup_had_focus) { hide_popup_now(); return; }
    if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) ||
        (GetAsyncKeyState(VK_RBUTTON) & 0x8000) ||
        (GetAsyncKeyState(VK_MBUTTON) & 0x8000)) {
        POINT pt; RECT rc;
        GetCursorPos(&pt); GetWindowRect(g_hwnd, &rc);
        if (!PtInRect(&rc, pt)) hide_popup_now();
    }
}
static void anim_tick(void) {
    ULONGLONG now = GetTickCount64(); int busy = 0;
    if (g_anim_dur > 0) {
        double t = (double)(now - g_anim_start) / g_anim_dur;
        if (t >= 1) {
            int was_out = g_fading_out;
            g_anim_dur = 0; g_fading_out = 0;
            if (was_out) ShowWindow(g_hwnd, SW_HIDE);
            set_alpha(255);
        } else {
            busy = 1;
            set_alpha((int)(g_anim_from_a + (g_anim_to_a - g_anim_from_a) * ease_out(t)));
            if (!g_fading_out) { RECT wr; GetWindowRect(g_hwnd, &wr);
                SetWindowPos(g_hwnd, NULL, wr.left,
                    g_popup_y + (int)(6 * (1 - ease_out(t))), 0, 0,
                    SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); }
        }
    }
    if (g_hover_t < 1) {
        g_hover_t = (now - g_hover_start) / 120.0;
        if (g_hover_t > 1) g_hover_t = 1; else busy = 1;
        RECT rc;
        if (g_hover >= 0 && SendMessageW(g_list, LB_GETITEMRECT, g_hover,
                                         (LPARAM)&rc) != LB_ERR)
            InvalidateRect(g_list, &rc, FALSE);
    }
    if (!busy) KillTimer(g_hwnd, TIMER_ANIM);
}
static void show_popup(void) {
    ULONGLONG now = GetTickCount64();
    if (now - g_last_toggle_at < 600) return; /* debounce: no flash */
    g_last_toggle_at = now;
    if (IsWindowVisible(g_hwnd) && !g_fading_out) { hide_popup(); return; }
    g_fading_out = 0;
    HWND fg = GetForegroundWindow();
    if (fg && fg != g_hwnd) g_prev_fg = fg;
    POINT pt; GetCursorPos(&pt);
    int W = 440, H = 620; RECT wa;
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    if (GetMonitorInfoW(mon, &mi)) wa = mi.rcWork;
    else SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = pt.x - W / 2, y = pt.y - 40;
    if (x + W > wa.right) x = wa.right - W;
    if (x < wa.left) x = wa.left;
    if (y + H > wa.bottom) y = wa.bottom - H;
    if (y < wa.top) y = wa.top;
    SetWindowTextW(g_search, L"");
    refresh_list();
    SendMessageW(g_list, LB_SETTOPINDEX, 0, 0);
    SendMessageW(g_list, LB_SETCURSEL, 0, 0);
    g_popup_shown_at = GetTickCount64();
    g_popup_x = x; g_popup_y = y; g_hover = -1; g_hover_t = 0;
    set_alpha(0);
    SetWindowPos(g_hwnd, HWND_TOPMOST, x, y + (g_anim_enabled ? 6 : 0), W, H, SWP_SHOWWINDOW);
    g_anim_start = GetTickCount64();
    g_anim_dur = g_anim_enabled ? 180 : 0;
    if (!g_anim_enabled) set_alpha(255);
    g_anim_from_a = 0; g_anim_to_a = 255;
    anim_timer_start();
    HRGN rgn = CreateRoundRectRgn(0, 0, W + 1, H + 1, 40, 40); /* r=14 */
    SetWindowRgn(g_hwnd, rgn, TRUE);
    {
        BringWindowToTop(g_hwnd); SetForegroundWindow(g_hwnd);
        SetActiveWindow(g_hwnd);
    }
    SetFocus(g_list);
    g_popup_had_focus = (GetForegroundWindow() == g_hwnd);
    reinstall_mouse_hook();
    SetTimer(g_hwnd, TIMER_WATCH, 100, NULL);
}

/* ---------- drawing: minimal, like system Win+V ---------- */

/* GDI+ flat API: antialiased cards, shadows, line icons (no native look) */
static ULONG_PTR g_gdip = 0;
static void gp_init(void) {
    GdiplusStartupInput in = {0}; in.GdiplusVersion = 1;
    GdiplusStartup(&g_gdip, &in, NULL);
}
static GpGraphics *gp_begin(HDC dc) {
    GpGraphics *g = NULL; GdipCreateFromHDC(dc, &g);
    if (g) { GdipSetSmoothingMode(g, SmoothingModeAntiAlias);
             GdipSetPixelOffsetMode(g, PixelOffsetModeHalf); }
    return g;
}
static void gp_path_round(GpPath **path, float x, float y, float w, float h, float r) {
    GdipCreatePath(FillModeAlternate, path);
    float d = r * 2;
    GdipAddPathArc(*path, x, y, d, d, 180, 90);
    GdipAddPathArc(*path, x + w - d, y, d, d, 270, 90);
    GdipAddPathArc(*path, x + w - d, y + h - d, d, d, 0, 90);
    GdipAddPathArc(*path, x, y + h - d, d, d, 90, 90);
    GdipClosePathFigure(*path);
}
static DWORD argb(int a, COLORREF c) {
    return ((DWORD)a << 24) | ((DWORD)GetRValue(c) << 16) |
           ((DWORD)GetGValue(c) << 8) | GetBValue(c);
}
static void gp_fill_round(HDC dc, RECT rc, int rad, COLORREF fill, int alpha) {
    GpGraphics *g = gp_begin(dc); if (!g) return;
    GpPath *path = NULL; GpSolidFill *br = NULL;
    gp_path_round(&path, (float)rc.left, (float)rc.top,
                  (float)(rc.right - rc.left), (float)(rc.bottom - rc.top), (float)rad);
    GdipCreateSolidFill(argb(alpha, fill), &br);
    GdipFillPath(g, (GpBrush *)br, path);
    GdipDeleteBrush((GpBrush *)br); GdipDeletePath(path); GdipDeleteGraphics(g);
}
static void gp_stroke_round(HDC dc, RECT rc, int rad, COLORREF col, float width) {
    GpGraphics *g = gp_begin(dc); if (!g) return;
    GpPath *path = NULL; GpPen *pen = NULL;
    gp_path_round(&path, rc.left + width / 2, rc.top + width / 2,
                  rc.right - rc.left - width, rc.bottom - rc.top - width, (float)rad);
    GdipCreatePen1(argb(255, col), width, UnitPixel, &pen);
    GdipDrawPath(g, pen, path);
    GdipDeletePen(pen); GdipDeletePath(path); GdipDeleteGraphics(g);
}
static void gp_card(HDC dc, RECT rc, int rad, int elevated) {
    /* layered soft shadow, then white card, then hairline border */
    RECT sh = rc; sh.top += elevated ? 3 : 2; sh.bottom += elevated ? 3 : 2;
    sh.left += 1; sh.right -= 1;
    gp_fill_round(dc, sh, rad, RGB(15,23,42), elevated ? 26 : 16);
    RECT sh2 = rc; sh2.top += 1; sh2.bottom += 1;
    gp_fill_round(dc, sh2, rad, RGB(15,23,42), 12);
    gp_fill_round(dc, rc, rad, CARD_BG, 255);
    gp_stroke_round(dc, rc, rad, CARD_BORDER, 1.0f);
}
static void gp_line(HDC dc, float x1, float y1, float x2, float y2,
                    COLORREF col, float width) {
    GpGraphics *g = gp_begin(dc); if (!g) return;
    GpPen *pen = NULL;
    GdipCreatePen1(argb(255, col), width, UnitPixel, &pen);
    GdipSetPenLineCap197819(pen, LineCapRound, LineCapRound, DashCapRound);
    GdipDrawLine(g, pen, x1, y1, x2, y2);
    GdipDeletePen(pen); GdipDeleteGraphics(g);
}
static void gp_circle(HDC dc, int cx, int cy, int r, COLORREF fill, int alpha) {
    GpGraphics *g = gp_begin(dc); if (!g) return;
    GpSolidFill *br = NULL;
    GdipCreateSolidFill(argb(alpha, fill), &br);
    GdipFillEllipse(g, (GpBrush *)br, (float)(cx - r), (float)(cy - r),
                    (float)(2 * r), (float)(2 * r));
    GdipDeleteBrush((GpBrush *)br); GdipDeleteGraphics(g);
}
/* hand-drawn line icons: pin / close / search / trash */
static void draw_pin_icon(HDC dc, int cx, int cy, int filled) {
    COLORREF col = filled ? RGB(17,24,39) : RGB(156,163,175);
    GpGraphics *g = gp_begin(dc); if (!g) return;
    GpPath *path = NULL; GdipCreatePath(FillModeAlternate, &path);
    /* pin head: rounded diamond, needle below */
    GdipAddPathLine(path, cx - 5.0f, cy - 6.0f, cx + 5.0f, cy - 6.0f);
    GdipAddPathLine(path, cx + 3.0f, cy + 2.0f, cx - 3.0f, cy + 2.0f);
    GdipClosePathFigure(path);
    if (filled) {
        GpSolidFill *br = NULL; GdipCreateSolidFill(argb(255, col), &br);
        GdipFillPath(g, (GpBrush *)br, path); GdipDeleteBrush((GpBrush *)br);
    } else {
        GpPen *pen = NULL; GdipCreatePen1(argb(255, col), 1.4f, UnitPixel, &pen);
        GdipSetPenLineJoin(pen, LineJoinRound);
        GdipDrawPath(g, pen, path); GdipDeletePen(pen);
    }
    GdipDeletePath(path); GdipDeleteGraphics(g);
    gp_line(dc, cx, cy + 2.0f, cx, cy + 8.0f, col, 1.4f);
    gp_line(dc, cx - 6.0f, cy - 6.0f, cx + 6.0f, cy - 6.0f, col, 1.4f);
}
static void draw_close_icon(HDC dc, int cx, int cy, COLORREF col) {
    gp_line(dc, cx - 4.0f, cy - 4.0f, cx + 4.0f, cy + 4.0f, col, 1.4f);
    gp_line(dc, cx + 4.0f, cy - 4.0f, cx - 4.0f, cy + 4.0f, col, 1.4f);
}
static void draw_search_icon(HDC dc, int cx, int cy, COLORREF col) {
    GpGraphics *g = gp_begin(dc); if (!g) return;
    GpPen *pen = NULL; GdipCreatePen1(argb(255, col), 1.6f, UnitPixel, &pen);
    GdipDrawEllipse(g, pen, cx - 7.0f, cy - 7.0f, 13.0f, 13.0f);
    GdipDeletePen(pen); GdipDeleteGraphics(g);
    gp_line(dc, cx + 4.0f, cy + 4.0f, cx + 9.0f, cy + 9.0f, col, 1.6f);
}

static void meta_text(Item *it, wchar_t *out, size_t cap) {
    if (it->kind == 1) { lstrcpynW(out, L"图片", (int)cap); return; }
    if (it->kind == 2) { const wchar_t *dot = wcsrchr(it->text, L'.');
        StringCchPrintfW(out, cap, L"文件%s%s", dot ? L" · " : L"", dot ? dot + 1 : L""); return; }
    out[0] = 0;
}
static void draw_item_inner(DRAWITEMSTRUCT *di) {
    int row = (int)di->itemID;
    if (row < 0 || row >= g_view_count) return;
    HDC dc = di->hDC; RECT rc = di->rcItem; int v = g_view[row];
    HBRUSH bg = CreateSolidBrush(PANEL_BG); FillRect(dc, &rc, bg); DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);
    if (v < 0) {
        SelectObject(dc, g_font); SetTextColor(dc, INK2);
        RECT tr = rc; tr.top += 34;
        DrawTextW(dc, L"暂无剪贴板历史\n复制文字后会出现在这里", -1, &tr,
                  DT_CENTER | DT_WORDBREAK);
        return;
    }
    int selected = (di->itemState & ODS_SELECTED) != 0;
    int hovered = (row == g_hover);
    RECT card = rc; card.left += 24; card.right -= 24;
    card.top += 6; card.bottom -= 6;
    COLORREF fill = selected ? RGB(233,234,237)
                    : hovered ? RGB(238,239,242) : RGB(241,242,244);
    gp_fill_round(dc, card, 16, fill, 255);
    /* one-line bold title, grey meta below, like the reference */
    wchar_t title[256]; lstrcpynW(title, g_items[v].text, 256);
    for (wchar_t *q = title; *q; q++) if (*q == L'\r' || *q == L'\n') *q = L' ';
    SelectObject(dc, g_font_card); SetTextColor(dc, RGB(17,24,39));
    int tx = card.left + 24;
    if (g_items[v].kind == 1 && g_items[v].thumb) {
        HDC mdc = CreateCompatibleDC(dc); HGDIOBJ ob = SelectObject(mdc, g_items[v].thumb);
        BITMAP bm; GetObject(g_items[v].thumb, sizeof(bm), &bm);
        int th = card.bottom - card.top - 20, tw = th;
        StretchBlt(dc, tx, card.top + 10, tw, th, mdc, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);
        SelectObject(mdc, ob); DeleteDC(mdc); tx += tw + 14;
    } else if (g_items[v].kind == 2) {
        SHFILEINFOW sfi = {0};
        if (SHGetFileInfoW(g_items[v].text, 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_SMALLICON)) {
            DrawIconEx(dc, tx, (card.top + card.bottom) / 2 - 16, sfi.hIcon, 32, 32, 0, NULL, DI_NORMAL);
            DestroyIcon(sfi.hIcon);
        }
        tx += 46;
    }
    RECT tr = {tx, card.top + 8, card.right - 64, card.top + 52};
    DrawTextW(dc, title, -1, &tr, DT_WORDBREAK | DT_END_ELLIPSIS | DT_TOP | DT_NOPREFIX);
    wchar_t meta[64]; meta_text(&g_items[v], meta, 64);
    SelectObject(dc, g_font_small); SetTextColor(dc, RGB(138,143,152));
    RECT mr = {tx, card.top + 58, card.right - 64, card.bottom - 10};
    if (meta[0]) DrawTextW(dc, meta, -1, &mr, DT_SINGLELINE | DT_VCENTER);
    if (g_items[v].cleaned) {
        SelectObject(dc, g_font_small); SetTextColor(dc, RGB(138,143,152));
        RECT cr = {card.right - 72, card.top + 4, card.right - 12, card.top + 22};
        DrawTextW(dc, L"已清理", -1, &cr, DT_RIGHT | DT_SINGLELINE | DT_TOP | DT_NOPREFIX);
    }
    /* right circle: hollow ring unpinned, solid dark pinned */
    int cx = card.right - 34, cy = (card.top + card.bottom) / 2;
    if (g_items[v].pinned) {
        gp_circle(dc, cx, cy, 8, RGB(38,40,44), 255);
    } else {
        GpGraphics *g = gp_begin(dc);
        if (g) { GpPen *pen = NULL;
            GdipCreatePen1(argb(255, RGB(176,181,189)), 2.0f, UnitPixel, &pen);
            GdipDrawEllipse(g, pen, cx - 8.0f, cy - 8.0f, 16.0f, 16.0f);
            GdipDeletePen(pen); GdipDeleteGraphics(g); }
    }
}
static void draw_item(DRAWITEMSTRUCT *di) {
    RECT rc = di->rcItem;
    HDC mem = CreateCompatibleDC(di->hDC);
    HBITMAP bmp = CreateCompatibleBitmap(di->hDC, rc.right - rc.left,
                                         rc.bottom - rc.top);
    if (!mem || !bmp) { draw_item_inner(di); return; }
    HGDIOBJ ob = SelectObject(mem, bmp);
    DRAWITEMSTRUCT d2 = *di; d2.hDC = mem;
    OffsetRect(&d2.rcItem, -rc.left, -rc.top);
    draw_item_inner(&d2);
    BitBlt(di->hDC, rc.left, rc.top, rc.right - rc.left,
           rc.bottom - rc.top, mem, 0, 0, SRCCOPY);
    SelectObject(mem, ob); DeleteObject(bmp); DeleteDC(mem);
}

static void draw_button(DRAWITEMSTRUCT *di) {
    HDC dc = di->hDC; RECT rc = di->rcItem;
    HBRUSH bg = CreateSolidBrush(PANEL_BG); FillRect(dc, &rc, bg); DeleteObject(bg);
    wchar_t txt[64]; GetWindowTextW(di->hwndItem, txt, 64);
    SetBkMode(dc, TRANSPARENT);
    RECT br = rc; br.left += 2; br.right -= 2; br.top += 4; br.bottom -= 4;
    gp_fill_round(dc, br, 10, (di->itemState & ODS_SELECTED) ? RGB(220,38,38) : RGB(254,226,226), 255);
    SetTextColor(dc, (di->itemState & ODS_SELECTED) ? RGB(255,255,255) : RGB(185,28,28));
    SelectObject(dc, g_font);
    DrawTextW(dc, txt, -1, &br, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
}

static void paint_panel(HWND hwnd) {
    PAINTSTRUCT ps; HDC dc = BeginPaint(hwnd, &ps);
    RECT rc; GetClientRect(hwnd, &rc);
    HBRUSH bg = CreateSolidBrush(PANEL_BG); FillRect(dc, &rc, bg); DeleteObject(bg);
    /* hairline window border */
    gp_stroke_round(dc, rc, 20, RGB(229,231,235), 1.0f);
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, g_font_title); SetTextColor(dc, RGB(17,24,39));
    RECT tr = {26, 20, rc.right - 140, 62};
    DrawTextW(dc, L"PurePaste", -1, &tr, DT_SINGLELINE | DT_VCENTER);
    EndPaint(hwnd, &ps);
}
static LRESULT CALLBACK list_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEWHEEL) {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        int top = (int)SendMessageW(hwnd, LB_GETTOPINDEX, 0, 0);
        int cnt = (int)SendMessageW(hwnd, LB_GETCOUNT, 0, 0);
        RECT crc; GetClientRect(hwnd, &crc);
        int page = 96 ? (crc.bottom - crc.top) / 96 : 1; if (page < 1) page = 1;
        int maxtop = cnt > page ? cnt - page : 0;
        int nt = top + ((delta < 0) ? 1 : -1);
        if (nt < 0) nt = 0; if (nt > maxtop) nt = maxtop;
        if (nt == top) return 0;
        SendMessageW(hwnd, LB_SETTOPINDEX, nt, 0);
        return 0;
    }
    if (msg == WM_MOUSEMOVE) {
        int row = LOWORD((int)SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, lp));
        if (row != g_hover) {
            int old = g_hover; g_hover = row;
            g_hover_t = 0; g_hover_start = GetTickCount64(); anim_timer_start();
            RECT rc;
            if (old >= 0 && SendMessageW(hwnd, LB_GETITEMRECT, old,
                                         (LPARAM)&rc) != LB_ERR)
                InvalidateRect(hwnd, &rc, FALSE);
            if (row >= 0 && SendMessageW(hwnd, LB_GETITEMRECT, row,
                                         (LPARAM)&rc) != LB_ERR)
                InvalidateRect(hwnd, &rc, FALSE);
        }
    } else if (msg == WM_LBUTTONDOWN) {
        int x = (short)LOWORD(lp);
        DWORD hit = (DWORD)SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, lp);
        int row = LOWORD(hit);
        if (!HIWORD(hit) && row >= 0 && row < g_view_count && g_view[row] >= 0) {
            RECT rc, irc; GetClientRect(hwnd, &rc);
            SendMessageW(hwnd, LB_GETITEMRECT, row, (LPARAM)&irc);
            int y = (short)HIWORD(lp); int idx = g_view[row];
            if (x < 24 || x > rc.right - 24 ||
                y < irc.top + 6 || y > irc.bottom - 6) return 0;
            select_row(row);
            if (x > rc.right - 72 && x < rc.right - 36 &&
                y > irc.top + 24 && y < irc.bottom - 24) {
                toggle_pin(idx); refresh_list(); return 0;
            }
            paste_item(idx); return 0;
        }
        if (row >= 0 && row < g_view_count && g_view[row] < 0) return 0;
    }
    return CallWindowProcW(g_list_old, hwnd, msg, wp, lp);
}
static void show_menu(void) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, IDM_OPEN, L"打开剪贴板历史（Win+V）");
    AppendMenuW(menu, MF_STRING | (g_takeover ? MF_CHECKED : 0),
                IDM_TAKEOVER, L"接管 Win+V");
    AppendMenuW(menu, MF_STRING | (autostart_get() ? MF_CHECKED : 0),
                IDM_AUTOSTART, L"开机自启");
    AppendMenuW(menu, MF_STRING, IDM_CLEAR, L"清空未固定的");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, IDM_ABOUT, L"关于");
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"退出");
    POINT pt; GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, NULL);
    DestroyMenu(menu);
}

/* ---------- keyboard hook: Win+V + Ctrl+C+C, light & fast ---------- */
static LRESULT CALLBACK kb_proc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        KBDLLHOOKSTRUCT *kb = (KBDLLHOOKSTRUCT *)lp;
        if (!(kb->flags & LLKHF_INJECTED)) {
            if (kb->vkCode == VK_LCONTROL || kb->vkCode == VK_RCONTROL) {
                if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) g_ctrl_down = 1;
                else if (wp == WM_KEYUP || wp == WM_SYSKEYUP) {
                    if (!((GetAsyncKeyState(VK_LCONTROL) |
                           GetAsyncKeyState(VK_RCONTROL)) & 0x8000))
                        g_ctrl_down = 0;
                }
            }
            if (kb->vkCode == 'C') {
                if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) {
                    if (!(GetAsyncKeyState('C') & 0x8000)) g_c_down = 0;
                    int ctrl = g_ctrl_down ||
                        ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0);
                    if (ctrl && !g_c_down && g_clean_enabled) {
                        ULONGLONG now = GetTickCount64();
                        if (g_last_copy && now - g_last_copy <= DOUBLE_MS) {
                            g_last_copy = 0;
                            PostMessageW(g_hwnd, WM_DOCLEAN, 0, 0);
                        } else g_last_copy = now;
                    }
                    g_c_down = 1;
                } else if (wp == WM_KEYUP || wp == WM_SYSKEYUP) g_c_down = 0;
            }
            if (kb->vkCode == VK_LWIN || kb->vkCode == VK_RWIN) {
                if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) g_win_down = 1;
                else if (wp == WM_KEYUP || wp == WM_SYSKEYUP) {
                    g_win_down = 0; g_suppress_v_up = 0;
                }
            } else if (kb->vkCode == 'V' && g_takeover) {
                int win_held = g_win_down ||
                    (GetAsyncKeyState(VK_LWIN) & 0x8000) ||
                    (GetAsyncKeyState(VK_RWIN) & 0x8000);
                if ((wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) && win_held) {
                    if (!g_suppress_v_up) PostMessageW(g_hwnd, WM_SHOWPOPUP, 0, 0);
                    g_suppress_v_up = 1;
                    return 1;
                }
                if ((wp == WM_KEYUP || wp == WM_SYSKEYUP) && g_suppress_v_up) {
                    g_suppress_v_up = 0; return 1;
                }
            }
        }
    }
    return CallNextHookEx(g_hook, code, wp, lp);
}

static LRESULT CALLBACK mouse_proc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && IsWindowVisible(g_hwnd) &&
        (wp == WM_LBUTTONDOWN || wp == WM_RBUTTONDOWN ||
         wp == WM_MBUTTONDOWN || wp == WM_XBUTTONDOWN)) {
        MSLLHOOKSTRUCT *ms = (MSLLHOOKSTRUCT *)lp;
        RECT rc; GetWindowRect(g_hwnd, &rc);
        if (!PtInRect(&rc, ms->pt) &&
            GetTickCount64() - g_popup_shown_at >= POPUP_GUARD_MS)
            PostMessageW(g_hwnd, WM_CLOSEPOPUP, 0, 0);
    }
    return CallNextHookEx(g_mouse_hook, code, wp, lp);
}
static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CLIPBOARDUPDATE: on_clipboard_update(); return 0;
    case WM_DOCLEAN:
        g_clean_tries = 0; SetTimer(hwnd, TIMER_CLEAN, 120, NULL); return 0;
    case WM_TIMER:
        if (wp == 96) { KillTimer(hwnd, 96);
            HWND target = g_paste_target;
            if (!target || !IsWindow(target) || GetForegroundWindow() != target) {
                tray_tip(L"PurePaste", L"已复制到剪贴板，请手动按 Ctrl+V 粘贴");
            } else {
                INPUT in[4] = {0};
                in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_CONTROL; in[0].ki.wScan = (WORD)MapVirtualKeyW(VK_CONTROL, MAPVK_VK_TO_VSC);
                in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = 'V'; in[1].ki.wScan = (WORD)MapVirtualKeyW('V', MAPVK_VK_TO_VSC);
                in[2].type = INPUT_KEYBOARD; in[2].ki.wVk = 'V'; in[2].ki.dwFlags = KEYEVENTF_KEYUP;
                in[3].type = INPUT_KEYBOARD; in[3].ki.wVk = VK_CONTROL; in[3].ki.dwFlags = KEYEVENTF_KEYUP;
                if (SendInput(4, in, sizeof(INPUT)) != 4)
                    tray_tip(L"PurePaste", L"已复制到剪贴板，请手动按 Ctrl+V 粘贴");
            }
        }
        else if (wp == 97) { KillTimer(hwnd, 97); save_all_real(); }
        else if (wp == 98) { KillTimer(hwnd, 98); g_pending_seq = 0; on_clipboard_update_real(); }
        else if (wp == 99) on_clipboard_update();
        else if (wp == TIMER_CLEAN) {
            if (do_clean() || ++g_clean_tries >= 12) KillTimer(hwnd, TIMER_CLEAN);
            else SetTimer(hwnd, TIMER_CLEAN, 100, NULL);
        } else if (wp == TIMER_ANIM) anim_tick();
        else if (wp == TIMER_WATCH) popup_watch_tick();
        else if (wp == TIMER_HOOK) {
            if (g_hook) UnhookWindowsHookEx(g_hook);
            g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, kb_proc, g_inst, 0);
            g_c_down = 0; g_ctrl_down = 0; g_win_down = 0;
        }
        return 0;
    case WM_HOTKEY: if (wp == ID_HOTKEY) show_popup(); return 0;
    case WM_SHOWPOPUP: {
        INPUT in[2] = {{0},{0}};
        in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = 0xFC;
        in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = 0xFC;
        in[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof(INPUT));
        show_popup(); return 0;
    }
    case WM_CLOSEPOPUP: hide_popup_now(); return 0;
    case WM_TRAYICON:
        if (lp == WM_RBUTTONUP) show_menu();
        else if (lp == WM_LBUTTONUP) {
            HWND fg = GetForegroundWindow();
            if (fg && fg != g_hwnd) g_prev_fg = fg;
            show_popup();
        }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE) g_popup_had_focus = 1;
        else if (IsWindowVisible(hwnd)) {
            HWND other = (HWND)lp;
            if (GetTickCount64() - g_popup_shown_at < POPUP_GUARD_MS)
                return 0;
            if (other && (other == hwnd || IsChild(hwnd, other) ||
                          GetWindow(other, GW_OWNER) == hwnd)) return 0;
            hide_popup_now();
        }
        return 0;
    case WM_ACTIVATEAPP:
        if (!wp && IsWindowVisible(hwnd) &&
            GetTickCount64() - g_popup_shown_at >= POPUP_GUARD_MS)
            hide_popup_now();
        return 0;
    case WM_PAINT: paint_panel(hwnd); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_NCHITTEST: {
        LRESULT hit = DefWindowProcW(hwnd, msg, wp, lp);
        if (hit == HTCLIENT) {
            POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
            ScreenToClient(hwnd, &pt);
            if (pt.y < 50) return HTCAPTION;
        }
        return hit;
    }
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *di = (DRAWITEMSTRUCT *)lp;
        if (wp == IDC_LIST) draw_item(di); else draw_button(di);
        return TRUE;
    }
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT *mi = (MEASUREITEMSTRUCT *)lp;
        int v = (mi->itemID < (UINT)g_view_count) ? g_view[mi->itemID] : 0;
        mi->itemHeight = (v == -3) ? 120 : (v == -1 || v == -2) ? 32 :
            96;
        return TRUE;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        HDC dc = (HDC)wp;
        int is_edit = ((HWND)lp == g_search);
        SetBkColor(dc, is_edit ? CARD_BG : PANEL_BG);
        SetTextColor(dc, INK);
        static HBRUSH white = NULL, panel = NULL;
        if (!white) white = CreateSolidBrush(CARD_BG);
        if (!panel) panel = CreateSolidBrush(PANEL_BG);
        return (LRESULT)(is_edit ? white : panel);
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_SEARCH:
            if (HIWORD(wp) == EN_CHANGE) refresh_list();
            break;
        case IDM_OPEN: show_popup(); break;
        case IDC_PIN: {
            int idx = selected_item();
            if (idx >= 0) { toggle_pin(idx); refresh_list(); }
            break;
        }
        case IDC_DEL: {
            int idx = selected_item();
            if (idx >= 0) { delete_item(idx); refresh_list(); }
            break;
        }
        case IDC_CLEARPIN: {
            int np = 0;
            for (int i = 0; i < g_count; i++) if (g_items[i].pinned) np++;
            if (np && MessageBoxW(hwnd, L"确定要删除全部固定条目吗？删了找不回来。",
                    L"PurePaste", MB_YESNO | MB_ICONWARNING) == IDYES) {
                clear_group(1); refresh_list();
            }
            break;
        }
        case IDC_CLEARBTN:
        case IDM_CLEAR:
            clear_group(0);
            if (IsWindowVisible(hwnd)) refresh_list();
            break;
        case IDM_TAKEOVER:
            g_takeover = !g_takeover;
            reg_set(L"TakeoverWinV", (DWORD)g_takeover);
            tray_tip(L"PurePaste",
                     g_takeover ? L"已接管 Win+V"
                                : L"已取消接管 Win+V，可用 Ctrl+Shift+V");
            break;
        case IDM_AUTOSTART: {
            int want = !autostart_get();
            if (want && running_from_temp()) {
                MessageBoxW(hwnd,
                    L"你现在是从压缩包或临时文件夹里直接打开的，"
                    L"这个位置关机后就没了，开机自启记了也找不到。\n\n"
                    L"先把这个文件解压/复制到一个固定文件夹，"
                    L"再从那里打开它、勾选开机自启。",
                    L"PurePaste", MB_OK | MB_ICONWARNING);
                break;
            }
            if (autostart_set(want))
                MessageBoxW(hwnd,
                    want ? L"开机自启已打开，下次开机它会自动运行。"
                         : L"开机自启已关闭。",
                    L"PurePaste", MB_OK | MB_ICONINFORMATION);
            else
                MessageBoxW(hwnd,
                    L"没设置成功，可能是被杀毒软件拦了。"
                    L"把这个文件加入杀毒软件的信任名单后再试一次。",
                    L"PurePaste", MB_OK | MB_ICONWARNING);
            break;
        }
        case IDM_ABOUT:
            MessageBoxW(hwnd,
                L"PurePaste 2.6.3\n\n连按两次 Ctrl+C 清理格式只留纯文字。\n"
                L"按 Win+V（或 Ctrl+Shift+V）打开，点一条就粘贴回去。\n"
                L"最近在上、已固定在下方，同一个列表，实心图钉是已固定。\n"
                L"点图钉固定/取消，×删除，右上角可清空未固定。点窗口外面关闭不粘贴。\n"
                L"顶部可搜索；上下键选、Home/End 到顶/底、回车粘、"
                L"Ctrl+P 固定、Delete 删除、Esc 关闭。\n"
                L"只记录文字；密码管理器标记的内容不记录。\n"
                L"右键托盘图标可开关接管 Win+V 和开机自启。",
                L"关于 PurePaste", MB_OK | MB_ICONINFORMATION);
            break;
        case IDM_EXIT: DestroyWindow(hwnd); break;
        }
        return 0;
    case WM_DESTROY:
        RemoveClipboardFormatListener(hwnd);
        UnregisterHotKey(hwnd, ID_HOTKEY);
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show) {
    (void)prev; (void)cmd; (void)show;
    g_inst = inst;
    SetProcessDPIAware();
    gp_init();
    HANDLE mutex = CreateMutexW(NULL, TRUE, L"CopyPlusPlusLite_SingleInstance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        /* upgrade: quit the old instance so new icon/hook take over */
        return 0; /* another instance running: exit quietly, do not kill it */
    }
    g_takeover = 1; reg_set(L"TakeoverWinV", 1); /* 2.2.1 re-enable Win+V */
    { BOOL anim = TRUE;
      if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &anim, 0))
          g_anim_enabled = anim ? 1 : 0; }
    g_clean_enabled = (int)reg_get(L"Enabled", 1);
    g_notify = (int)reg_get(L"Notify", 1);
    if (autostart_get() && !running_from_temp()) autostart_set(1);
    migrate_legacy_data();
    load_file(L"pinned.dat", 1);
    load_file(L"history.dat", 0);
    trim_unpinned();
    g_fmt_exclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    g_fmt_caninclude = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    g_fmt_ignore = RegisterClipboardFormatW(L"Clipboard Viewer Ignore");
    g_font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                         0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
    g_font_small = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0,
                               DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                               L"Microsoft YaHei UI");
    g_font_title = CreateFontW(-22, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0,
                               DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                               L"Microsoft YaHei UI");
    g_font_card = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0,
                              DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                              L"Microsoft YaHei UI");
    g_font_icon = CreateFontW(-16, 0, 0, 0, FW_NORMAL, 0, 0, 0,
                              DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                              L"Segoe MDL2 Assets");
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = wnd_proc; wc.hInstance = inst;
    wc.lpszClassName = L"CopyPlusPlusLiteWnd";
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.style = CS_DROPSHADOW;
    wc.hbrBackground = CreateSolidBrush(PANEL_BG);
    RegisterClassW(&wc);
    g_hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
                             wc.lpszClassName, L"剪贴板", WS_POPUP,
                             0, 0, 440, 620, NULL, NULL, inst, NULL);
    if (!g_hwnd) return 1;
    { /* Win11 rounded corners only; plain backdrop, no acrylic */
        HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
        if (dwm) {
            typedef HRESULT (WINAPI *DwmSetAttr)(HWND, DWORD, LPCVOID, DWORD);
            DwmSetAttr set_attr = (DwmSetAttr)GetProcAddress(dwm, "DwmSetWindowAttribute");
            if (set_attr) {
                int corner = 2; set_attr(g_hwnd, 33, &corner, sizeof(corner));
                int backdrop = 1; set_attr(g_hwnd, 38, &backdrop, sizeof(backdrop));
            }
        }
    }
    SetLayeredWindowAttributes(g_hwnd, 0, 255, LWA_ALPHA);
    g_search = CreateWindowExW(0, L"EDIT", L"",
        WS_CHILD | ES_AUTOHSCROLL,
        38, 92, 364, 24, g_hwnd, (HMENU)IDC_SEARCH, inst, NULL);
    SendMessageW(g_search, EM_SETCUEBANNER, TRUE, (LPARAM)L"搜索剪贴板历史");
    g_list = CreateWindowExW(0, L"LISTBOX", L"",
        WS_CHILD | WS_VISIBLE | LBS_OWNERDRAWVARIABLE |
        LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_HASSTRINGS,
        0, 84, 440, 520, g_hwnd, (HMENU)IDC_LIST, inst, NULL);
    g_list_old = (WNDPROC)SetWindowLongPtrW(g_list, GWLP_WNDPROC,
                                            (LONG_PTR)list_proc);
    g_btn_del = CreateWindowW(L"BUTTON", L"删除",
        WS_CHILD | BS_OWNERDRAW,
        12, 522, 396, 34, g_hwnd, (HMENU)IDC_DEL, inst, NULL);
    g_btn_clear = CreateWindowW(L"BUTTON", L"清空未固定",
        WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
        440 - 24 - 92, 24, 92, 32, g_hwnd, (HMENU)IDC_CLEARBTN, inst, NULL);
    SendMessageW(g_search, WM_SETFONT, (WPARAM)g_font, TRUE);
    SendMessageW(g_list, WM_SETFONT, (WPARAM)g_font, TRUE);
    refresh_list();
    AddClipboardFormatListener(g_hwnd);
    g_last_seq = GetClipboardSequenceNumber();
    RegisterHotKey(g_hwnd, ID_HOTKEY, MOD_CONTROL | MOD_SHIFT, 'V');
    memset(&g_nid, 0, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid); g_nid.hWnd = g_hwnd; g_nid.uID = ID_TRAY;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    lstrcpynW(g_nid.szTip, L"PurePaste：Win+V 历史 · Ctrl+C+C 清理",
              ARRAYSIZE(g_nid.szTip));
    Shell_NotifyIconW(NIM_ADD, &g_nid);
    g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, kb_proc, inst, 0);
    SetTimer(g_hwnd, TIMER_HOOK, 30000, NULL); SetTimer(g_hwnd, 99, 500, NULL);
    if (!g_hook)
        tray_tip(L"PurePaste", L"Win+V 接管没装上，先用 Ctrl+Shift+V 打开");
    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (IsWindowVisible(g_hwnd) && m.message == WM_KEYDOWN) {
            int handled = 1;
            switch (m.wParam) {
            case VK_ESCAPE: hide_popup(); break;
            case VK_RETURN: {
                int idx = selected_item();
                if (idx >= 0) paste_item(idx);
                break;
            }
            case VK_UP: move_sel(-1); break;
            case VK_DOWN: move_sel(1); break;
            case VK_HOME: jump_sel(0); break;
            case VK_END: jump_sel(1); break;
            case 'P':
                if (GetAsyncKeyState(VK_CONTROL) & 0x8000) {
                    int idx = selected_item();
                    if (idx >= 0) { toggle_pin(idx); refresh_list(); }
                } else handled = 0;
                break;
            default: handled = 0; break;
            }
            if (handled) continue;
        }
        TranslateMessage(&m); DispatchMessageW(&m);
    }
    if (g_hook) UnhookWindowsHookEx(g_hook);
    if (g_mouse_hook) UnhookWindowsHookEx(g_mouse_hook);
    if (mutex) CloseHandle(mutex);
    return 0;
}
