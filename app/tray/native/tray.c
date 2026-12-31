/*
 * The native half of `tray`: the notification-area icon, the window's close button and files dropped on the window, on Windows.
 *
 * The icon's clicks and menu come back to the window as messages, which this file's window procedure takes before the
 * toolkit's. A menu command that plays, pauses or skips posts the media key's hotkey id to the window, so it takes the
 * same path as the key. Dropped paths are kept here until the app takes them, and a posted hotkey id wakes it. Elsewhere nothing is
 * shown and every call does nothing.
 */
#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <stdlib.h>
#include <string.h>

/* The ids the window registers for the media keys (MEDIA_PLAY, MEDIA_NEXT, MEDIA_PREV in app/bloodlx/main.blood), and its WAKE. */
#define BL_HOTKEY_PLAY 1u
#define BL_HOTKEY_NEXT 2u
#define BL_HOTKEY_PREV 3u
#define BL_HOTKEY_WAKE 4u

#define BL_TRAY_MSG (WM_APP + 0x51)
#define BL_TRAY_UID 1u
#define ID_SHOW 101u
#define ID_PLAY 102u
#define ID_NEXT 103u
#define ID_PREV 104u
#define ID_QUIT 105u

static BOOL english = FALSE;
static BOOL added = FALSE;
static BOOL quitting = FALSE;
static HWND main_hwnd = NULL;
static WNDPROC prev_proc = NULL;
static UINT taskbar_created = 0u;
static NOTIFYICONDATAW nid;
/* The paths the app has not taken yet: UTF-8, each with a 0 byte after it. Only the window's thread touches them. */
static uint8_t *paths = NULL;
static size_t paths_len = 0;

struct FindCtx {
    DWORD pid;
    HWND found;
};

/* The window the app opened: this process's top-level window with the title app_name() gives it. */
static BOOL CALLBACK find_main(HWND hwnd, LPARAM lp) {
    struct FindCtx *c = (struct FindCtx *)lp;
    DWORD pid = 0u;
    wchar_t title[64];
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != c->pid || GetWindowTextW(hwnd, title, 64) == 0) return TRUE;
    if (lstrcmpW(title, L"BloodLX") != 0) return TRUE;
    c->found = hwnd;
    return FALSE;
}

static BOOL tray_icon_add(void) {
    nid.cbSize = sizeof nid;
    nid.hWnd = main_hwnd;
    nid.uID = BL_TRAY_UID;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = BL_TRAY_MSG;
    /* shortcut: the generic application icon, not BloodLX's own, upgrade when the exe carries an icon resource */
    nid.hIcon = LoadIconW(NULL, MAKEINTRESOURCEW(32512));
    lstrcpynW(nid.szTip, L"BloodLX", (int)(sizeof nid.szTip / sizeof nid.szTip[0]));
    added = Shell_NotifyIconW(NIM_ADD, &nid);
    return added;
}

static void show_window(HWND hwnd) {
    ShowWindow(hwnd, IsIconic(hwnd) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(hwnd);
}

static void show_menu(HWND hwnd) {
    POINT pt;
    HMENU m = CreatePopupMenu();
    if (!m) return;
    GetCursorPos(&pt);
    AppendMenuW(m, MF_STRING, ID_SHOW, english ? L"Show window" : L"显示窗口");
    AppendMenuW(m, MF_SEPARATOR, 0u, NULL);
    AppendMenuW(m, MF_STRING, ID_PLAY, english ? L"Play / pause" : L"播放 / 暂停");
    AppendMenuW(m, MF_STRING, ID_NEXT, english ? L"Next" : L"下一首");
    AppendMenuW(m, MF_STRING, ID_PREV, english ? L"Previous" : L"上一首");
    AppendMenuW(m, MF_SEPARATOR, 0u, NULL);
    AppendMenuW(m, MF_STRING, ID_QUIT, english ? L"Quit" : L"退出");
    /* The menu closes on a click elsewhere only when the window is its foreground window. */
    SetForegroundWindow(hwnd);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
    DestroyMenu(m);
    PostMessageW(hwnd, WM_NULL, 0u, 0);
}

/* Room for `more` bytes at the end of the paths, or NULL when there is no memory for them. */
static uint8_t *paths_room(size_t more) {
    uint8_t *grown = realloc(paths, paths_len + more);
    if (!grown) return NULL;
    paths = grown;
    return paths + paths_len;
}

static void take_drop(HWND hwnd, HDROP drop) {
    UINT count = DragQueryFileW(drop, 0xFFFFFFFFu, NULL, 0u);
    for (UINT i = 0u; i < count; i++) {
        UINT len = DragQueryFileW(drop, i, NULL, 0u) + 1u;
        wchar_t *path = malloc(len * sizeof *path);
        if (!path) break;
        DragQueryFileW(drop, i, path, len);
        int n = WideCharToMultiByte(CP_UTF8, 0u, path, -1, NULL, 0, NULL, NULL);
        uint8_t *out = n > 0 ? paths_room((size_t)n) : NULL;
        if (out) paths_len += (size_t)WideCharToMultiByte(CP_UTF8, 0u, path, -1, (LPSTR)out, n, NULL, NULL);
        free(path);
    }
    DragFinish(drop);
    PostMessageW(hwnd, WM_HOTKEY, BL_HOTKEY_WAKE, 0);
}

static LRESULT CALLBACK tray_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == BL_TRAY_MSG) {
        if (LOWORD(lp) == WM_LBUTTONUP) show_window(hwnd);
        else if (LOWORD(lp) == WM_RBUTTONUP) show_menu(hwnd);
        return 0;
    }
    if (taskbar_created != 0u && msg == taskbar_created) {
        /* The shell restarted and took the icon with it. */
        (void)tray_icon_add();
    }
    if (msg == WM_CLOSE && added && !quitting) {
        /* The close button hides the window; the icon brings it back, and the music plays on.
         * shortcut: "added" means the shell took the icon, not that the user keeps it visible; a hidden icon is still one click away in the overflow, upgrade with a check on its visibility. */
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    }
    if (msg == WM_DROPFILES) {
        take_drop(hwnd, (HDROP)wp);
        return 0;
    }
    if (msg == WM_COMMAND) {
        switch (LOWORD(wp)) {
            case ID_SHOW: show_window(hwnd); return 0;
            case ID_PLAY: PostMessageW(hwnd, WM_HOTKEY, BL_HOTKEY_PLAY, 0); return 0;
            case ID_NEXT: PostMessageW(hwnd, WM_HOTKEY, BL_HOTKEY_NEXT, 0); return 0;
            case ID_PREV: PostMessageW(hwnd, WM_HOTKEY, BL_HOTKEY_PREV, 0); return 0;
            case ID_QUIT:
                quitting = TRUE;
                PostMessageW(hwnd, WM_CLOSE, 0u, 0);
                return 0;
            default: break;
        }
    }
    return CallWindowProcW(prev_proc, hwnd, msg, wp, lp);
}

/* Shows the icon and takes over the window's messages. 1 when the icon is shown, 0 when it is not; the close button then closes the window as usual. */
uint32_t bl_tray_add(uint32_t en) {
    struct FindCtx c;
    english = en != 0u;
    c.pid = GetCurrentProcessId();
    c.found = NULL;
    EnumWindows(find_main, (LPARAM)&c);
    if (!c.found) return 0u;
    main_hwnd = c.found;
    taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    prev_proc = (WNDPROC)SetWindowLongPtrW(main_hwnd, GWLP_WNDPROC, (LONG_PTR)tray_proc);
    if (!prev_proc) return 0u;
    DragAcceptFiles(main_hwnd, TRUE);
    return tray_icon_add() ? 1u : 0u;
}

void bl_tray_remove(void) {
    if (added) {
        (void)Shell_NotifyIconW(NIM_DELETE, &nid);
        added = FALSE;
    }
}

void bl_tray_set_english(uint32_t en) {
    english = en != 0u;
}

uint64_t bl_tray_paths_len(void) {
    return paths_len;
}

/* Moves the paths to `out`, which holds bl_tray_paths_len() bytes. */
void bl_tray_paths_take(uint8_t *out, size_t cap) {
    if (cap >= paths_len && paths_len > 0) memcpy(out, paths, paths_len);
    paths_len = 0;
}

#else

uint32_t bl_tray_add(uint32_t en) {
    (void)en;
    return 0u;
}

void bl_tray_remove(void) {}

void bl_tray_set_english(uint32_t en) {
    (void)en;
}

uint64_t bl_tray_paths_len(void) {
    return 0u;
}

void bl_tray_paths_take(uint8_t *out, size_t cap) {
    (void)out;
    (void)cap;
}

#endif
