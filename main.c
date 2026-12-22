/* Copy++ Lite - single-purpose clipboard text cleaner for Windows x64.
   Native C + Win32 only. Idle: message loop, no polling.
   Trigger: press Ctrl+C twice quickly (second within 600 ms);
   the clipboard text is cleaned in place, then Ctrl+V pastes it. */
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shellapi.h>
#include <string.h>
#include "clean.h"

#define WM_TRAYICON   (WM_APP + 1)
#define WM_DOCLEAN    (WM_APP + 2)
#define ID_TRAY       1
#define IDM_ENABLE    1001
#define IDM_NOTIFY    1002
#define IDM_AUTOSTART 1003
#define IDM_ABOUT     1004
#define IDM_EXIT      1005
#define TIMER_CLEAN   1
#define DOUBLE_MS     600
#define CLEAN_DELAY_MS 120  /* let the app finish its own copy first */

static HWND g_hwnd;
static HHOOK g_hook;
static NOTIFYICONDATAW g_nid;
static int g_enabled = 1;
static int g_notify = 1;
static ULONGLONG g_last_copy = 0;
static int g_c_down = 0;

static const wchar_t *REG_KEY = L"Software\\CopyPlusPlusLite";
static const wchar_t *RUN_KEY =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t *RUN_NAME = L"CopyPlusPlusLite";

static DWORD reg_get_dword(const wchar_t *name, DWORD def) {
    DWORD v = def, size = sizeof(v), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, REG_KEY, name,
                     RRF_RT_REG_DWORD, &type, &v, &size) != ERROR_SUCCESS)
        return def;
    return v;
}
static void reg_set_dword(const wchar_t *name, DWORD v) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_KEY, 0, NULL, 0,
                        KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&v, sizeof(v));
        RegCloseKey(k);
    }
}
static int autostart_get(void) {
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_NAME,
                        RRF_RT_REG_SZ, NULL, NULL, NULL) == ERROR_SUCCESS;
}
static void autostart_set(int on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0,
                      KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        wchar_t path[MAX_PATH + 2];
        DWORD n = GetModuleFileNameW(NULL, path + 1, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            path[0] = L'"';
            path[n + 1] = L'"';
            path[n + 2] = 0;
            RegSetValueExW(k, RUN_NAME, 0, REG_SZ,
                           (const BYTE *)path,
                           (DWORD)((n + 3) * sizeof(wchar_t)));
        }
    } else {
        RegDeleteValueW(k, RUN_NAME);
    }
    RegCloseKey(k);
}

/* ---- clipboard cleaning ---- */
static void do_clean(void) {
    if (!g_enabled) return;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return;
    if (!OpenClipboard(g_hwnd)) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    wchar_t *cleaned = NULL;
    if (h) {
        const wchar_t *src = (const wchar_t *)GlobalLock(h);
        if (src) {
            cleaned = cl_clean_text(src, L"\r\n");
            /* Always rewrite below, even if the text itself is
               unchanged: EmptyClipboard + CF_UNICODETEXT only
               strips RTF/HTML/fonts/colors/links/images, leaving
               pure plain text. */
            GlobalUnlock(h);
        }
    }
    int done = 0;
    if (cleaned) {
        size_t bytes = (wcslen(cleaned) + 1) * sizeof(wchar_t);
        HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (mem) {
            void *dst = GlobalLock(mem);
            memcpy(dst, cleaned, bytes);
            GlobalUnlock(mem);
            EmptyClipboard();  /* drops every other format */
            if (SetClipboardData(CF_UNICODETEXT, mem))
                done = 1;
            else
                GlobalFree(mem);
        }
        free(cleaned);
    }
    CloseClipboard();
    if (done && g_notify) {
        g_nid.uFlags = NIF_INFO;
        lstrcpynW(g_nid.szInfoTitle, L"Copy++轻量版",
                  ARRAYSIZE(g_nid.szInfoTitle));
        lstrcpynW(g_nid.szInfo, L"已清除所有格式，只保留纯文字，粘贴即可",
                  ARRAYSIZE(g_nid.szInfo));
        g_nid.dwInfoFlags = NIIF_INFO;
        Shell_NotifyIconW(NIM_MODIFY, &g_nid);
        g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    }
}

/* ---- low-level keyboard hook: detect Ctrl+C+C ---- */
static LRESULT CALLBACK kb_proc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        KBDLLHOOKSTRUCT *kb = (KBDLLHOOKSTRUCT *)lp;
        if (kb->vkCode == 'C') {
            if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) {
                int ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                if (ctrl && !g_c_down && g_enabled) {
                    ULONGLONG now = GetTickCount64();
                    if (g_last_copy && now - g_last_copy <= DOUBLE_MS) {
                        g_last_copy = 0;
                        PostMessageW(g_hwnd, WM_DOCLEAN, 0, 0);
                    } else {
                        g_last_copy = now;
                    }
                }
                g_c_down = 1;
            } else if (wp == WM_KEYUP || wp == WM_SYSKEYUP) {
                g_c_down = 0;
            }
        }
    }
    return CallNextHookEx(g_hook, code, wp, lp);
}

/* ---- tray menu ---- */
static void show_menu(void) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (g_enabled ? MF_CHECKED : 0),
                IDM_ENABLE, L"启用（Ctrl+C+C 清理）");
    AppendMenuW(menu, MF_STRING | (g_notify ? MF_CHECKED : 0),
                IDM_NOTIFY, L"清理后提示");
    AppendMenuW(menu, MF_STRING | (autostart_get() ? MF_CHECKED : 0),
                IDM_AUTOSTART, L"开机自启");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, IDM_ABOUT, L"关于");
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"退出");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, NULL);
    DestroyMenu(menu);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TRAYICON:
        if (lp == WM_RBUTTONUP || lp == WM_LBUTTONUP) show_menu();
        return 0;
    case WM_DOCLEAN:
        SetTimer(hwnd, TIMER_CLEAN, CLEAN_DELAY_MS, NULL);
        return 0;
    case WM_TIMER:
        if (wp == TIMER_CLEAN) {
            KillTimer(hwnd, TIMER_CLEAN);
            do_clean();
        }
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDM_ENABLE:
            g_enabled = !g_enabled;
            reg_set_dword(L"Enabled", (DWORD)g_enabled);
            break;
        case IDM_NOTIFY:
            g_notify = !g_notify;
            reg_set_dword(L"Notify", (DWORD)g_notify);
            break;
        case IDM_AUTOSTART:
            autostart_set(!autostart_get());
            break;
        case IDM_ABOUT:
            MessageBoxW(hwnd,
                L"Copy++轻量版\n\n"
                L"用法：选中文字，快速连按两次 Ctrl+C（Ctrl+C+C），"
                L"剪贴板里的段落空白、多余换行和空格会被自动清理，"
                L"所有格式（字体、颜色、超链接等）也会被清除，"
                L"只保留纯文字，然后 Ctrl+V 粘贴即可。\n\n"
                L"平时不干预剪贴板，单按 Ctrl+C 照常复制。\n"
                L"右键托盘图标可暂停、开关提示和开机自启。",
                L"关于 Copy++轻量版", MB_OK | MB_ICONINFORMATION);
            break;
        case IDM_EXIT:
            DestroyWindow(hwnd);
            break;
        }
        return 0;
    case WM_DESTROY:
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show) {
    (void)prev; (void)cmd; (void)show;
    HANDLE mutex = CreateMutexW(NULL, TRUE, L"CopyPlusPlusLite_SingleInstance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    g_enabled = (int)reg_get_dword(L"Enabled", 1);
    g_notify = (int)reg_get_dword(L"Notify", 1);

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.lpszClassName = L"CopyPlusPlusLiteWnd";
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    RegisterClassW(&wc);
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"Copy++轻量版",
                             0, 0, 0, 0, 0, HWND_MESSAGE, NULL, inst, NULL);
    if (!g_hwnd) return 1;

    memset(&g_nid, 0, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_hwnd;
    g_nid.uID = ID_TRAY;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    lstrcpynW(g_nid.szTip, L"Copy++轻量版：连按 Ctrl+C+C 清理段落空白",
              ARRAYSIZE(g_nid.szTip));
    Shell_NotifyIconW(NIM_ADD, &g_nid);

    g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, kb_proc, inst, 0);
    if (!g_hook) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        return 1;
    }

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    UnhookWindowsHookEx(g_hook);
    if (mutex) CloseHandle(mutex);
    return 0;
}
