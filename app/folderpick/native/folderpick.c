/*
 * The native half of `folderpick`: the system's folder dialog. Windows has the shell's browse dialog and macOS the open panel.
 * Elsewhere there is no such dialog here, so the answer is always "no folder".
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>

#define BL_PICK_PATH 32768

static int CALLBACK browse_init(HWND hwnd, UINT msg, LPARAM lp, LPARAM data) {
    (void)lp;
    if (msg == BFFM_INITIALIZED && data != 0) SendMessageW(hwnd, BFFM_SETSELECTIONW, TRUE, data);
    return 0;
}

/* Shows the dialog at the folder `start` (UTF-8, `start_len` bytes; 0 for none). 1 when a folder is picked: it is written to out
 * as UTF-8 with a terminating 0, and its length goes to got. 0 when the person cancels or the path does not fit in cap. */
int32_t bl_pick_folder(const uint8_t *start, size_t start_len, uint8_t *out, size_t cap, uint64_t *got) {
    wchar_t startw[BL_PICK_PATH];
    wchar_t picked[BL_PICK_PATH];
    int nw = 0;
    int32_t ok = 0;
    *got = 0;
    if (start_len > 0 && start_len < BL_PICK_PATH) {
        nw = MultiByteToWideChar(CP_UTF8, 0, (LPCSTR)start, (int)start_len, startw, BL_PICK_PATH - 1);
    }
    startw[nw] = 0;
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    BROWSEINFOW bi;
    memset(&bi, 0, sizeof bi);
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    bi.lpfn = browse_init;
    bi.lParam = nw > 0 ? (LPARAM)startw : 0;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (pidl != NULL) {
        if (SHGetPathFromIDListW(pidl, picked)) {
            int n = WideCharToMultiByte(CP_UTF8, 0, picked, -1, NULL, 0, NULL, NULL);
            if (n > 0 && (size_t)n <= cap) {
                WideCharToMultiByte(CP_UTF8, 0, picked, -1, (LPSTR)out, n, NULL, NULL);
                *got = (uint64_t)(n - 1);
                ok = 1;
            }
        }
        CoTaskMemFree(pidl);
    }
    if (SUCCEEDED(hr)) CoUninitialize();
    return ok;
}

#elif defined(__APPLE__)

#include <objc/objc.h>
#include <objc/message.h>
#include <objc/runtime.h>

/* The open panel for folders only. shortcut: it opens where it last was, not at `start`, upgrade by setting its directory URL. */
int32_t bl_pick_folder(const uint8_t *start, size_t start_len, uint8_t *out, size_t cap, uint64_t *got) {
    (void)start;
    (void)start_len;
    *got = 0;
    id panel = ((id (*)(Class, SEL))objc_msgSend)(objc_getClass("NSOpenPanel"), sel_registerName("openPanel"));
    if (panel == NULL) return 0;
    ((void (*)(id, SEL, BOOL))objc_msgSend)(panel, sel_registerName("setCanChooseFiles:"), NO);
    ((void (*)(id, SEL, BOOL))objc_msgSend)(panel, sel_registerName("setCanChooseDirectories:"), YES);
    ((void (*)(id, SEL, BOOL))objc_msgSend)(panel, sel_registerName("setAllowsMultipleSelection:"), NO);
    long r = ((long (*)(id, SEL))objc_msgSend)(panel, sel_registerName("runModal"));
    if (r != 1) return 0; /* NSModalResponseOK */
    id url = ((id (*)(id, SEL))objc_msgSend)(panel, sel_registerName("URL"));
    id path = ((id (*)(id, SEL))objc_msgSend)(url, sel_registerName("path"));
    const char *utf8 = ((const char *(*)(id, SEL))objc_msgSend)(path, sel_registerName("UTF8String"));
    if (utf8 == NULL) return 0;
    size_t n = strlen(utf8);
    if (n + 1 > cap) return 0;
    memcpy(out, utf8, n + 1);
    *got = (uint64_t)n;
    return 1;
}

#else

/* No folder dialog here: the answer is no folder, and the field keeps what it has. */
int32_t bl_pick_folder(const uint8_t *start, size_t start_len, uint8_t *out, size_t cap, uint64_t *got) {
    (void)start;
    (void)start_len;
    (void)out;
    (void)cap;
    *got = 0;
    return 0;
}

#endif
