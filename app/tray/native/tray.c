/*
 * The native half of `tray`: the notification-area icon, the window's close button, moving a window that has no title bar, dragging its
 * edges, the place it stands at, files dropped on it, the buttons under its picture in the taskbar and one running copy at a time, on Windows.
 * The names of the fonts, on Windows and macOS. And, on every system, text in GBK.
 *
 * The icon's clicks and menu come back to the window as messages, which this file's window procedure takes before the
 * toolkit's. A menu command that plays, pauses or skips posts the media key's hotkey id to the window, so it takes the
 * same path as the key. Dropped paths are kept here until the app takes them, and a posted hotkey id wakes it. Elsewhere nothing is
 * shown and all of these calls do nothing.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* tray.Place: the window while it is neither maximized nor minimized, counted as the system does in a WINDOWPLACEMENT. */
struct Place {
    int32_t x, y, w, h;
    bool zoomed;
};

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#define COBJMACROS
#include <dxgi.h>
#include <objbase.h>
#include <shobjidl.h>
#include <stdlib.h>
#include <string.h>

/* The ids the window registers for the media keys (MEDIA_PLAY, MEDIA_NEXT, MEDIA_PREV in app/bloodlx/main.blood), and its WAKE. */
#define BL_HOTKEY_PLAY 1u
#define BL_HOTKEY_NEXT 2u
#define BL_HOTKEY_PREV 3u
#define BL_HOTKEY_WAKE 4u
#define BL_HOTKEY_LOOK 5u

#define BL_TRAY_MSG (WM_APP + 0x51)
#define BL_TRAY_UID 1u
/* The kind of WM_COPYDATA a second start sends its paths with, also the answer to it, and the most bytes it takes. */
#define BL_COPY_PATHS 0x424C5850u
#define BL_COPY_MAX (1u << 20)
#define ID_SHOW 101u
#define ID_PLAY 102u
#define ID_NEXT 103u
#define ID_PREV 104u
#define ID_QUIT 105u

static BOOL english = FALSE;
static BOOL added = FALSE;
static BOOL hides = TRUE;
static BOOL quitting = FALSE;
static BOOL acrylic = FALSE;
static HWND main_hwnd = NULL;
static WNDPROC prev_proc = NULL;
static UINT taskbar_created = 0u;
static NOTIFYICONDATAW nid;
/* The paths the app has not taken yet: UTF-8, each with a 0 byte after it. Only the window's thread touches them. */
static uint8_t *paths = NULL;
static size_t paths_len = 0;

struct FindCtx {
    DWORD pid;
    BOOL other; /* the window of another copy, not of process pid */
    HWND found;
};

/* The window the app opened, hidden or not: a top-level window of the toolkit's class with the title app_name() gives it. */
static BOOL CALLBACK find_main(HWND hwnd, LPARAM lp) {
    struct FindCtx *c = (struct FindCtx *)lp;
    DWORD pid = 0u;
    wchar_t name[64];
    GetWindowThreadProcessId(hwnd, &pid);
    if ((pid != c->pid) != c->other) return TRUE;
    if (GetClassNameW(hwnd, name, 64) == 0 || lstrcmpW(name, L"BloodUiWindowClass") != 0) return TRUE;
    if (GetWindowTextW(hwnd, name, 64) == 0 || lstrcmpW(name, L"BloodLX") != 0) return TRUE;
    c->found = hwnd;
    return FALSE;
}

static HWND find_window(BOOL other) {
    struct FindCtx c = { GetCurrentProcessId(), other, NULL };
    EnumWindows(find_main, (LPARAM)&c);
    return c.found;
}

/* Shows the icon in the notification area, in the size for the taskbar's scale. build-windows.ps1 puts it into the exe as resource 1; a plain
 * `blood build` has none and gets the generic one. */
static BOOL tray_icon_add(void) {
    HWND bar = FindWindowW(L"Shell_TrayWnd", NULL);
    int size = GetSystemMetricsForDpi(SM_CXSMICON, bar ? GetDpiForWindow(bar) : GetDpiForSystem());
    HICON old = nid.hIcon;
    nid.hIcon = LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, 0u);
    if (!nid.hIcon) nid.hIcon = LoadIconW(NULL, MAKEINTRESOURCEW(32512));
    nid.cbSize = sizeof nid;
    nid.hWnd = main_hwnd;
    nid.uID = BL_TRAY_UID;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = BL_TRAY_MSG;
    lstrcpynW(nid.szTip, L"BloodLX", (int)(sizeof nid.szTip / sizeof nid.szTip[0]));
    added = Shell_NotifyIconW(NIM_ADD, &nid) || Shell_NotifyIconW(NIM_MODIFY, &nid);
    if (old) DestroyIcon(old);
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

/* The edge that is held, HTLEFT to HTBOTTOMRIGHT, or 0; where it was taken, and the window as it was then. The system drags an edge in a loop
 * of its own in which the app stands still, with its old picture in a window of another size. So the edge follows the pointer here. */
static WPARAM edge;
static POINT edge_from;
static RECT edge_rect;

static void edge_move(HWND hwnd) {
    MINMAXINFO least = { 0 };
    RECT r = edge_rect;
    POINT at;
    if (!GetCursorPos(&at)) return;
    (void)SendMessageW(hwnd, WM_GETMINMAXINFO, 0u, (LPARAM)&least);
    LONG w = least.ptMinTrackSize.x, h = least.ptMinTrackSize.y;
    if (edge == HTLEFT || edge == HTTOPLEFT || edge == HTBOTTOMLEFT) r.left = min(r.left + at.x - edge_from.x, r.right - w);
    if (edge == HTRIGHT || edge == HTTOPRIGHT || edge == HTBOTTOMRIGHT) r.right = max(r.right + at.x - edge_from.x, r.left + w);
    if (edge == HTTOP || edge == HTTOPLEFT || edge == HTTOPRIGHT) r.top = min(r.top + at.y - edge_from.y, r.bottom - h);
    if (edge == HTBOTTOM || edge == HTBOTTOMLEFT || edge == HTBOTTOMRIGHT) r.bottom = max(r.bottom + at.y - edge_from.y, r.top + h);
    SetWindowPos(hwnd, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

/* Mica takes on the colours of the desktop picture, acrylic blurs whatever lies behind the window. */
static void lay_material(HWND hwnd) {
    int kind = acrylic ? DWMSBT_TRANSIENTWINDOW : DWMSBT_MAINWINDOW;
    (void)DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &kind, sizeof kind);
}

/* The shapes of the buttons under the window's picture in the taskbar, those of Lilt (internal/app/thumbnail_bar.go, icons.go) on its grid of 24,
 * with the curves of the corners cut into lines. Pause is two bars, next and previous are two triangles that lie over each other a little. */
static const float PLAY[][2] = {{7, 4.6f}, {7, 19.4f}, {7.15f, 19.93f}, {7.54f, 20.3f}, {8.05f, 20.44f}, {8.6f, 20.3f}, {20.6f, 12.9f}, {20.94f, 12.52f},
    {21.05f, 12.05f}, {20.94f, 11.58f}, {20.6f, 11.2f}, {8.6f, 3.8f}, {8.05f, 3.6f}, {7.54f, 3.71f}, {7.15f, 4.07f}};
static const float BAR[][2] = {{6.9f, 4}, {8.6f, 4}, {9.14f, 4.11f}, {9.59f, 4.41f}, {9.89f, 4.86f}, {10, 5.4f}, {10, 18.6f}, {9.89f, 19.14f},
    {9.59f, 19.59f}, {9.14f, 19.89f}, {8.6f, 20}, {6.9f, 20}, {6.36f, 19.89f}, {5.91f, 19.59f}, {5.61f, 19.14f}, {5.5f, 18.6f}, {5.5f, 5.4f},
    {5.61f, 4.86f}, {5.91f, 4.41f}, {6.36f, 4.11f}};
static const float SKIP[][2] = {{3, 5.6f}, {3, 18.4f}, {3.15f, 18.93f}, {3.54f, 19.29f}, {4.05f, 19.4f}, {4.6f, 19.2f}, {14, 12.8f}, {14.34f, 12.44f},
    {14.45f, 12}, {14.34f, 11.56f}, {14, 11.2f}, {4.6f, 4.8f}, {4.05f, 4.6f}, {3.54f, 4.71f}, {3.15f, 5.07f}};

struct Shape {
    const float (*at)[2];
    int n;
    float second;  /* how far to the right of the first the same shape stands once more, 0 for once */
    float size;    /* of the grid */
    float middle;  /* where the grid's middle comes to lie, from the left */
    bool mirrored;
    unsigned ink;  /* how much of the colour there is where the shape covers a pixel, of 255 */
};
#define POINTS(shape) shape, (int)(sizeof shape / sizeof shape[0])

static bool covers(const struct Shape *s, float x, float y) {
    bool in = false;
    for (int i = 0, j = s->n - 1; i < s->n; j = i++) {
        const float *a = s->at[i], *b = s->at[j];
        if ((a[1] > y) != (b[1] > y) && x < (b[0] - a[0]) * (y - a[1]) / (b[1] - a[1]) + a[0]) in = !in;
    }
    return in;
}

/* A square icon of `px` pixels: the shape in `color` (0xRRGGBB) on nothing, smoothed by 8 by 8 points to a pixel. NULL when it cannot be made. */
static HICON shape_icon(const struct Shape *s, int px, uint32_t color) {
    /* The bytes of an icon without its directory: a header, the pixels from the bottom row up, and a mask that hides none of them. */
    size_t pixels = (size_t)px * (size_t)px * 4u, mask = (size_t)((px + 31) / 32) * 4u * (size_t)px;
    uint8_t *bytes = calloc(1u, sizeof(BITMAPINFOHEADER) + pixels + mask);
    if (!bytes) return NULL;
    *(BITMAPINFOHEADER *)bytes = (BITMAPINFOHEADER){ .biSize = sizeof(BITMAPINFOHEADER), .biWidth = px, .biHeight = 2 * px, .biPlanes = 1, .biBitCount = 32 };
    uint32_t *to = (uint32_t *)(bytes + sizeof(BITMAPINFOHEADER));
    for (int row = px - 1; row >= 0; row--) {
        for (int col = 0; col < px; col++) {
            unsigned hits = 0u;
            for (int k = 0; k < 64; k++) {
                float x = (((float)col + ((float)(k % 8) + 0.5f) / 8.0f) * 24.0f / (float)px - s->middle) / s->size + 12.0f;
                float y = (((float)row + ((float)(k / 8) + 0.5f) / 8.0f) * 24.0f / (float)px - 12.0f) / s->size + 12.0f;
                if (s->mirrored) x = 24.0f - x;
                if (covers(s, x, y) || (s->second > 0.0f && covers(s, x - s->second, y))) hits++;
            }
            *to++ = (hits * s->ink / 64u) << 24 | color;
        }
    }
    HICON icon = CreateIconFromResourceEx(bytes, (DWORD)(sizeof(BITMAPINFOHEADER) + pixels + mask), TRUE, 0x00030000u, px, px, 0u);
    free(bytes);
    return icon;
}

/* What the buttons say: there are songs to play, and one sounds. No buttons are asked for until the app says so the first time. */
static bool with_buttons = false;
static bool has_songs = false;
static bool sounding = false;
static bool laid = false;  /* the window's button in the taskbar has them */
static UINT button_created = 0u;

/* Gives the window's button in the taskbar its three buttons, or their new state. Without such a button, while the window is hidden for
 * instance, nothing comes of it: the shell tells the window of each one it makes, and then this is called again. */
static void lay_buttons(void) {
    static ITaskbarList3 *list = NULL;
    static const struct Shape prev = { POINTS(SKIP), 7.5f, 0.56f, 12.0f, true, 219u };
    static const struct Shape next = { POINTS(SKIP), 7.5f, 0.56f, 12.0f, false, 219u };
    static const struct Shape play = { POINTS(PLAY), 0.0f, 0.66f, 11.6f, false, 255u };
    static const struct Shape pause = { POINTS(BAR), 8.5f, 0.62f, 12.0f, false, 255u };
    if (!with_buttons) return;
    if (!list && FAILED(CoCreateInstance(&CLSID_TaskbarList, NULL, CLSCTX_INPROC_SERVER, &IID_ITaskbarList3, (void **)&list))) return;
    /* The taskbar's own light or dark, which can be another than that of the apps. */
    DWORD light = 0u, size = sizeof light;
    (void)RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"SystemUsesLightTheme", RRF_RT_REG_DWORD, NULL, &light, &size);
    uint32_t color = light != 0u ? 0x1a211eu : 0xeceeedu;
    int px = GetSystemMetricsForDpi(SM_CXICON, GetDpiForWindow(main_hwnd));
    const struct Shape *shapes[3] = { &prev, sounding ? &pause : &play, &next };
    const wchar_t *names[3] = { english ? L"Previous" : L"上一首", sounding ? (english ? L"Pause" : L"暂停") : (english ? L"Play" : L"播放"), english ? L"Next" : L"下一首" };
    const UINT ids[3] = { ID_PREV, ID_PLAY, ID_NEXT };
    THUMBBUTTON b[3] = { 0 };
    for (int i = 0; i < 3; i++) {
        b[i].dwMask = THB_ICON | THB_TOOLTIP | THB_FLAGS;
        b[i].iId = ids[i];
        b[i].hIcon = shape_icon(shapes[i], px, color);
        b[i].dwFlags = has_songs ? THBF_ENABLED : THBF_DISABLED;
        lstrcpynW(b[i].szTip, names[i], (int)(sizeof b[i].szTip / sizeof b[i].szTip[0]));
    }
    /* They can be added once, and from then on only changed: a second time changes nothing, and is no failure either. */
    if (laid) (void)ITaskbarList3_ThumbBarUpdateButtons(list, main_hwnd, 3u, b);
    else laid = SUCCEEDED(ITaskbarList3_ThumbBarAddButtons(list, main_hwnd, 3u, b));
    for (int i = 0; i < 3; i++) if (b[i].hIcon) DestroyIcon(b[i].hIcon);
}

static LRESULT CALLBACK tray_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCHITTEST) {
        /* The window has no title bar, but the toolkit still calls its top strip one, and a press there would never reach the app. The app
         * draws that strip and says itself where a press moves the window (bl_tray_drag). The caption buttons and the edges stay as they are. */
        LRESULT hit = CallWindowProcW(prev_proc, hwnd, msg, wp, lp);
        return hit == HTCAPTION ? HTCLIENT : hit;
    }
    if (msg == WM_NCLBUTTONDOWN && wp >= HTLEFT && wp <= HTBOTTOMRIGHT && GetCursorPos(&edge_from) && GetWindowRect(hwnd, &edge_rect)) {
        edge = wp;
        SetCapture(hwnd);
        return 0;
    }
    if (edge != 0u && msg == WM_MOUSEMOVE) {
        edge_move(hwnd);
        return 0;
    }
    if (edge != 0u && msg == WM_LBUTTONUP) {
        ReleaseCapture();
        return 0;
    }
    if (msg == WM_CAPTURECHANGED) edge = 0u;
    if (msg == BL_TRAY_MSG) {
        if (LOWORD(lp) == WM_LBUTTONUP) show_window(hwnd);
        else if (LOWORD(lp) == WM_RBUTTONUP) show_menu(hwnd);
        return 0;
    }
    if (taskbar_created != 0u && msg == taskbar_created) {
        /* The shell restarted and took the icon with it, or the main screen has another scale now and the icon is still there. */
        (void)tray_icon_add();
    }
    if (button_created != 0u && msg == button_created) {
        laid = false;
        lay_buttons();
    }
    if (msg == WM_CLOSE && added && hides && !quitting) {
        /* The close button hides the window, unless the settings say that it ends the app; the icon brings it back, and the music plays on.
         * shortcut: "added" means the shell took the icon, not that the user keeps it visible; a hidden icon is still one click away in the overflow, upgrade with a check on its visibility. */
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    }
    if (msg == WM_DROPFILES) {
        take_drop(hwnd, (HDROP)wp);
        return 0;
    }
    if (msg == WM_COPYDATA) {
        const COPYDATASTRUCT *sent = (const COPYDATASTRUCT *)lp;
        if (sent->dwData == BL_COPY_PATHS && sent->cbData <= BL_COPY_MAX) {
            uint8_t *out = sent->cbData > 0 ? paths_room(sent->cbData) : NULL;
            if (out) {
                memcpy(out, sent->lpData, sent->cbData);
                paths_len += sent->cbData;
            }
            show_window(hwnd);
            PostMessageW(hwnd, WM_HOTKEY, BL_HOTKEY_WAKE, 0);
            return BL_COPY_PATHS;
        }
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
    if (msg == WM_SETTINGCHANGE && lp != 0 && wcscmp((const wchar_t *)lp, L"ImmersiveColorSet") == 0) PostMessageW(hwnd, WM_HOTKEY, BL_HOTKEY_LOOK, 0);
    if (msg == WM_HOTKEY && wp == BL_HOTKEY_LOOK) lay_buttons();
    LRESULT answer = CallWindowProcW(prev_proc, hwnd, msg, wp, lp);
    /* The toolkit knows Mica only, and lays it again in these three. */
    if (acrylic && (msg == WM_NCACTIVATE || msg == WM_ACTIVATE || msg == WM_SETTINGCHANGE)) lay_material(hwnd);
    return answer;
}

/* Whether the process runs from another file than this one: a version that was put beside it. False when the system does not say. */
static bool other_file(DWORD pid) {
    wchar_t theirs[1024], ours[1024];
    DWORD n = 1024u, m = 1024u;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return false;
    bool known = QueryFullProcessImageNameW(p, 0u, theirs, &n) && QueryFullProcessImageNameW(GetCurrentProcess(), 0u, ours, &m);
    CloseHandle(p);
    return known && CompareStringOrdinal(theirs, (int)n, ours, (int)m, TRUE) != CSTR_EQUAL;
}

/* Called at start. With another copy open, shows its window, gives it these paths (UTF-8, each with a 0 byte after it) and answers 1: this
 * copy is to end. 0 when this is the only copy. The first copy owns the mutex until it ends, so a copy that is just closing is waited for.
 * A copy from another file is told to quit, as its own menu does, and this one goes on: an old version hidden in the tray would otherwise
 * come up each time a person opens the new one. Every version since the first with the mutex knows ID_QUIT, so its number has to stay.
 * shortcut: when the other copy does not answer for 8 seconds (it hangs), this one starts beside it and the last to write its settings wins,
 * upgrade when the player can say so in a window. */
uint32_t bl_tray_hand_over(const uint8_t *bytes, size_t len) {
    HANDLE first = CreateMutexW(NULL, TRUE, L"Local\\BloodLX.OneCopy");
    if (!first || GetLastError() != ERROR_ALREADY_EXISTS) return 0u;
    ULONGLONG end = GetTickCount64() + 8000u;
    bool told = false;
    while (GetTickCount64() < end) {
        HWND hwnd = told ? NULL : find_window(TRUE);
        if (hwnd) {
            COPYDATASTRUCT data = { BL_COPY_PATHS, (DWORD)len, (void *)bytes };
            DWORD pid = 0u;
            DWORD_PTR answer = 0u;
            GetWindowThreadProcessId(hwnd, &pid);
            if (other_file(pid) && PostMessageW(hwnd, WM_COMMAND, ID_QUIT, 0)) {
                told = true;
                continue;
            }
            /* Lets the other copy come to the front: this one has that right, as the person just started it. */
            AllowSetForegroundWindow(pid);
            if (SendMessageTimeoutW(hwnd, WM_COPYDATA, 0u, (LPARAM)&data, SMTO_ABORTIFHUNG, 3000u, &answer) && answer == BL_COPY_PATHS) return 1u;
        }
        if (WaitForSingleObject(first, 100u) != WAIT_TIMEOUT) return 0u;
    }
    return 0u;
}

/* pkg/ui reads this variable when it opens its window. */
void bl_tray_grey_letters(void) {
    SetEnvironmentVariableA("BLOOD_UI_CLEARTYPE", "0");
}

/* Shows the icon in the notification area and takes over the window's messages. 1 when the icon is shown, 0 when it is not; the close button then closes the window as usual. */
uint32_t bl_tray_add(uint32_t en) {
    english = en != 0u;
    main_hwnd = find_window(FALSE);
    if (!main_hwnd) return 0u;
    taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    button_created = RegisterWindowMessageW(L"TaskbarButtonCreated");
    prev_proc = (WNDPROC)SetWindowLongPtrW(main_hwnd, GWLP_WNDPROC, (LONG_PTR)tray_proc);
    if (!prev_proc) return 0u;
    DragAcceptFiles(main_hwnd, TRUE);
    return tray_icon_add() ? 1u : 0u;
}

/* 1 while the window is hidden or minimized. */
uint32_t bl_tray_away(void) {
    return main_hwnd && (!IsWindowVisible(main_hwnd) || IsIconic(main_hwnd)) ? 1u : 0u;
}

/* 1 when the system has Mica: build 22621, Windows 11 22H2, and later. GetVersion would name an older system than there is. */
uint32_t bl_tray_glass(void) {
    LONG (WINAPI *version)(OSVERSIONINFOW *) = (LONG (WINAPI *)(OSVERSIONINFOW *))(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    OSVERSIONINFOW v = { .dwOSVersionInfoSize = sizeof v };
    return version && version(&v) == 0 && v.dwBuildNumber >= 22621u ? 1u : 0u;
}

/* 1 when there is no graphics card: then pkg/ui has the processor draw, which BLOOD_UI_FORCE_WARP tells it to do for a test.
 * shortcut: a card too old for pkg/ui counts as one, upgrade when pkg/ui says what it draws with. */
uint32_t bl_tray_soft(void) {
    IDXGIFactory1 *all = NULL;
    IDXGIAdapter1 *one = NULL;
    bool card = false;
    if (GetEnvironmentVariableA("BLOOD_UI_FORCE_WARP", NULL, 0u) != 0u) return 1u;
    if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&all))) return 0u;
    for (UINT i = 0u; !card && IDXGIFactory1_EnumAdapters1(all, i, &one) == S_OK; i++) {
        DXGI_ADAPTER_DESC1 d;
        /* Microsoft's Basic Render Driver does not always say that it is software. */
        card = SUCCEEDED(IDXGIAdapter1_GetDesc1(one, &d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && !(d.VendorId == 0x1414u && d.DeviceId == 0x8Cu);
        IDXGIAdapter1_Release(one);
    }
    IDXGIFactory1_Release(all);
    return card ? 0u : 1u;
}

/* Lays acrylic behind the window in place of Mica, or Mica again. */
void bl_tray_set_acrylic(uint32_t on) {
    acrylic = on != 0u;
    if (main_hwnd) lay_material(main_hwnd);
}

/* The left button went down on a place that moves the window: moves it with the pointer, as a press on a title bar does, and the second press
 * of a double click fills the screen or goes back. The presses are counted here, as the toolkit starts over when the system moves the window. */
void bl_tray_drag(void) {
    static ULONGLONG last;
    static POINT last_at;
    ULONGLONG now = GetTickCount64();
    POINT at;
    if (!main_hwnd || !GetCursorPos(&at)) return;
    BOOL twice = now - last <= GetDoubleClickTime() && abs(at.x - last_at.x) * 2 <= GetSystemMetrics(SM_CXDOUBLECLK)
        && abs(at.y - last_at.y) * 2 <= GetSystemMetrics(SM_CYDOUBLECLK);
    last = twice ? 0u : now;
    last_at = at;
    /* A button that went up before the app got here would leave the window stuck to the pointer. */
    if (!twice && GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) >= 0) return;
    POINT in = at;
    ScreenToClient(main_hwnd, &in);
    /* The toolkit holds the pointer since the press: it has to see the button go up first, or the system does neither of the two. */
    PostMessageW(main_hwnd, WM_LBUTTONUP, 0u, MAKELPARAM(in.x, in.y));
    if (twice) PostMessageW(main_hwnd, WM_SYSCOMMAND, IsZoomed(main_hwnd) ? SC_RESTORE : SC_MAXIMIZE, 0);
    else PostMessageW(main_hwnd, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(at.x, at.y));
}

/* 1 with the window's place, 0 without a window. */
uint32_t bl_tray_place(struct Place *out) {
    WINDOWPLACEMENT p = { .length = sizeof p };
    if (!main_hwnd || !GetWindowPlacement(main_hwnd, &p)) return 0u;
    const RECT *r = &p.rcNormalPosition;
    bool zoomed = IsZoomed(main_hwnd) || (IsIconic(main_hwnd) && (p.flags & WPF_RESTORETOMAXIMIZED) != 0u);
    *out = (struct Place){ r->left, r->top, r->right - r->left, r->bottom - r->top, zoomed };
    return 1u;
}

/* Puts the window where it stood, no larger than the screen; in the middle of one when none shows 100 by 50 pixels of it. */
void bl_tray_set_place(const struct Place *at) {
    RECT r = { at->x, at->y, at->x + at->w, at->y + at->h }, seen;
    MONITORINFO on = { .cbSize = sizeof on };
    if (!main_hwnd || !GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTOPRIMARY), &on)) return;
    /* A placement counts from the corner that the taskbar leaves free, not from that of the screen. */
    RECT free_part = on.rcWork;
    OffsetRect(&free_part, on.rcMonitor.left - on.rcWork.left, on.rcMonitor.top - on.rcWork.top);
    LONG most_w = free_part.right - free_part.left, most_h = free_part.bottom - free_part.top;
    LONG w = min(at->w, most_w), h = min(at->h, most_h);
    if (IntersectRect(&seen, &r, &free_part) && seen.right - seen.left >= min(100, w) && seen.bottom - seen.top >= min(50, h)) {
        if (w < at->w) r.left = free_part.left;
        r.top = h < at->h ? free_part.top : max(r.top, free_part.top);
    } else {
        r.left = free_part.left + (most_w - w) / 2;
        r.top = free_part.top + (most_h - h) / 2;
    }
    r.right = r.left + w;
    r.bottom = r.top + h;
    /* On a screen of another scale the toolkit gives the window another size as it arrives there, so it goes there first. */
    SetWindowPos(main_hwnd, NULL, r.left, r.top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    WINDOWPLACEMENT p = { .length = sizeof p, .showCmd = at->zoomed ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL, .rcNormalPosition = r };
    SetWindowPlacement(main_hwnd, &p);
}

void bl_tray_remove(void) {
    if (added) {
        (void)Shell_NotifyIconW(NIM_DELETE, &nid);
        added = FALSE;
    }
}

void bl_tray_set_english(uint32_t en) {
    english = en != 0u;
    lay_buttons();
}

/* What the buttons under the window's picture in the taskbar say from now on. */
void bl_tray_set_buttons(uint32_t songs, uint32_t sounds) {
    if (!main_hwnd || (with_buttons && has_songs == (songs != 0u) && sounding == (sounds != 0u))) return;
    with_buttons = true;
    has_songs = songs != 0u;
    sounding = sounds != 0u;
    lay_buttons();
}

void bl_tray_set_hides(uint32_t on) {
    hides = on != 0u;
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

uint32_t bl_tray_hand_over(const uint8_t *bytes, size_t len) {
    (void)bytes;
    (void)len;
    return 0u;
}

void bl_tray_grey_letters(void) {}

uint32_t bl_tray_add(uint32_t en) {
    (void)en;
    return 0u;
}

uint32_t bl_tray_away(void) {
    return 0u;
}

uint32_t bl_tray_glass(void) {
    return 0u;
}

uint32_t bl_tray_soft(void) {
    return 0u;
}

void bl_tray_set_acrylic(uint32_t on) {
    (void)on;
}

void bl_tray_drag(void) {}

uint32_t bl_tray_place(struct Place *out) {
    (void)out;
    return 0u;
}

void bl_tray_set_place(const struct Place *at) {
    (void)at;
}

void bl_tray_remove(void) {}

void bl_tray_set_english(uint32_t en) {
    (void)en;
}

void bl_tray_set_buttons(uint32_t songs, uint32_t sounds) {
    (void)songs;
    (void)sounds;
}

void bl_tray_set_hides(uint32_t on) {
    (void)on;
}

uint64_t bl_tray_paths_len(void) {
    return 0u;
}

void bl_tray_paths_take(uint8_t *out, size_t cap) {
    (void)out;
    (void)cap;
}

#endif

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <CoreFoundation/CFStringEncodingExt.h>
#include <CoreText/CoreText.h>
#include <string.h>
#elif !defined(_WIN32)
#include <iconv.h>
#endif

#if defined(_WIN32)

/* DirectWrite's header is C++ only, so its objects are seen here as what they are: a pointer to a table of calls, each at its fixed place. */
typedef struct Com {
    void **calls;
} Com;

__declspec(dllimport) HRESULT WINAPI DWriteCreateFactory(int type, const GUID *iid, Com **factory);

static void com_release(Com *o) {
    ((ULONG(STDMETHODCALLTYPE *)(Com *))o->calls[2])(o);
}

/* Writes the English name of a font family, or its first one where it has none, with a 0 byte after it. The bytes written, 0 when it does not fit. */
static size_t family_name(Com *family, uint8_t *out, size_t room) {
    Com *names = NULL; /* IDWriteLocalizedStrings */
    if (FAILED(((HRESULT(STDMETHODCALLTYPE *)(Com *, Com **))family->calls[6])(family, &names))) return 0u;
    UINT32 at = 0u;
    BOOL there = FALSE;
    HRESULT hr = ((HRESULT(STDMETHODCALLTYPE *)(Com *, const wchar_t *, UINT32 *, BOOL *))names->calls[4])(names, L"en-us", &at, &there);
    if (FAILED(hr) || !there) at = 0u;
    wchar_t wide[256];
    hr = ((HRESULT(STDMETHODCALLTYPE *)(Com *, UINT32, wchar_t *, UINT32))names->calls[8])(names, at, wide, 256u);
    com_release(names);
    /* Without room the call would say how much it needs, and write nothing. */
    int n = FAILED(hr) || room == 0u ? 0 : WideCharToMultiByte(CP_UTF8, 0u, wide, -1, (char *)out, (int)room, NULL, NULL);
    return n > 0 ? (size_t)n : 0u;
}

#endif

/* Writes the names of the system's font families as UTF-8, each with a 0 byte after it, and returns the bytes written. Names for which `cap`, which
 * is less than 2^31, has no room are left out. */
uint64_t bl_tray_fonts(uint8_t *out, size_t cap) {
    size_t used = 0;
#if defined(_WIN32)
    static const GUID factory_iid = {0xb859ee5au, 0xd838u, 0x4b5bu, {0xa2u, 0xe8u, 0x1au, 0xdcu, 0x7du, 0x93u, 0xdbu, 0x48u}};
    Com *factory = NULL; /* IDWriteFactory */
    Com *fonts = NULL;   /* IDWriteFontCollection */
    if (FAILED(DWriteCreateFactory(0 /* shared */, &factory_iid, &factory))) return 0u;
    if (SUCCEEDED(((HRESULT(STDMETHODCALLTYPE *)(Com *, Com **, BOOL))factory->calls[3])(factory, &fonts, FALSE))) {
        UINT32 n = ((UINT32(STDMETHODCALLTYPE *)(Com *))fonts->calls[3])(fonts);
        for (UINT32 i = 0u; i < n; i++) {
            Com *family = NULL;
            if (FAILED(((HRESULT(STDMETHODCALLTYPE *)(Com *, UINT32, Com **))fonts->calls[4])(fonts, i, &family))) continue;
            used += family_name(family, out + used, cap - used);
            com_release(family);
        }
        com_release(fonts);
    }
    com_release(factory);
#elif defined(__APPLE__)
    CFArrayRef names = CTFontManagerCopyAvailableFontFamilyNames();
    if (names == NULL) return 0u;
    for (CFIndex i = 0; i < CFArrayGetCount(names); i++) {
        CFStringRef name = (CFStringRef)CFArrayGetValueAtIndex(names, i);
        /* The system's hidden fonts begin with a dot. */
        if (CFStringHasPrefix(name, CFSTR("."))) continue;
        char *to = (char *)out + used;
        if (CFStringGetCString(name, to, (CFIndex)(cap - used), kCFStringEncodingUTF8)) used += strlen(to) + 1u;
    }
    CFRelease(names);
#else
    (void)out;
    (void)cap;
#endif
    return used;
}

/* Reads text in GB 18030, which holds all of GBK, by the system's own table, and writes it as UTF-8. The bytes written, or 0 when the text is
 * not GB 18030. tray.blood sees to it that `len` is 1 to 2^24 and `cap` twice as much, which is enough: 2 bytes become 4 at the most. */
uint64_t bl_tray_from_gbk(const uint8_t *text, size_t len, uint8_t *out, size_t cap) {
#if defined(_WIN32)
    /* A UTF-16 unit takes a byte of the text or more, so `len` units hold it all. */
    wchar_t *wide = (wchar_t *)malloc(len * sizeof(wchar_t));
    if (wide == NULL) return 0u;
    int n = MultiByteToWideChar(54936u, MB_ERR_INVALID_CHARS, (const char *)text, (int)len, wide, (int)len);
    if (n > 0) n = WideCharToMultiByte(CP_UTF8, 0u, wide, n, (char *)out, (int)cap, NULL, NULL);
    free(wide);
    return n > 0 ? (uint64_t)n : 0u;
#elif defined(__APPLE__)
    CFStringRef s = CFStringCreateWithBytes(NULL, text, (CFIndex)len, kCFStringEncodingGB_18030_2000, false);
    if (s == NULL) return 0u;
    CFIndex units = CFStringGetLength(s);
    CFIndex used = 0;
    CFIndex done = CFStringGetBytes(s, CFRangeMake(0, units), kCFStringEncodingUTF8, 0, false, out, (CFIndex)cap, &used);
    CFRelease(s);
    return done == units ? (uint64_t)used : 0u;
#else
    iconv_t to_utf8 = iconv_open("UTF-8", "GB18030");
    if (to_utf8 == (iconv_t)-1) return 0u;
    char *from = (char *)text;
    char *to = (char *)out;
    size_t room = cap;
    size_t lost = iconv(to_utf8, &from, &len, &to, &room);
    (void)iconv_close(to_utf8);
    return lost == (size_t)-1 ? 0u : (uint64_t)(cap - room);
#endif
}
