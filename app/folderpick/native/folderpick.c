/*
 * The native half of `folderpick`: the system's dialog for one folder or for files. Windows has the shell's open dialog and
 * macOS the open panel. Elsewhere there is no such dialog here.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/*
 * bl_pick_paths shows the dialog at the folder `start` (UTF-8; "" for the last one used). With `pattern` "" one folder is picked,
 * else one or more files that match it ("*.mp3;*.wav"). The picked paths go to `out`, UTF-8, each with a 0 byte after it, and their
 * bytes in all to `got`. 1 when something is picked, 0 when the person cancels, -1 when the dialog does not open.
 * shortcut: past `cap` bytes the rest of the paths is left out, upgrade when a pick of thousands of files at once matters.
 */

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define COBJMACROS
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>

#define BL_PICK_TEXT 32768

static wchar_t *wide(const uint8_t *text, size_t len, wchar_t *out) {
    int n = len > 0 && len < BL_PICK_TEXT ? MultiByteToWideChar(CP_UTF8, 0, (LPCSTR)text, (int)len, out, BL_PICK_TEXT - 1) : 0;
    out[n] = 0;
    return out;
}

int32_t bl_pick_paths(const uint8_t *start, size_t start_len, const uint8_t *pattern, size_t pattern_len, uint8_t *out, size_t cap, uint64_t *got) {
    static wchar_t startw[BL_PICK_TEXT], patternw[BL_PICK_TEXT];
    IFileOpenDialog *dlg = NULL;
    IShellItemArray *items = NULL;
    IShellItem *folder = NULL;
    DWORD opts = 0, count = 0;
    int32_t rc = -1;
    *got = 0;
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&dlg))) goto done;
    if (FAILED(IFileOpenDialog_GetOptions(dlg, &opts))) goto done;
    opts |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | (pattern_len == 0 ? FOS_PICKFOLDERS : FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST);
    if (FAILED(IFileOpenDialog_SetOptions(dlg, opts))) goto done;
    if (pattern_len > 0) {
        wide(pattern, pattern_len, patternw);
        COMDLG_FILTERSPEC spec = { patternw, patternw };
        (void)IFileOpenDialog_SetFileTypes(dlg, 1, &spec);
    }
    wide(start, start_len, startw);
    /* The shell reads only backslashes; the field in Settings takes both. */
    for (wchar_t *p = startw; *p; p++) if (*p == L'/') *p = L'\\';
    if (startw[0] && SUCCEEDED(SHCreateItemFromParsingName(startw, NULL, &IID_IShellItem, (void **)&folder))) {
        (void)IFileOpenDialog_SetFolder(dlg, folder);
    }
    /* Owned by the player's window, so it stays above it. */
    HRESULT shown = IFileOpenDialog_Show(dlg, GetActiveWindow());
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) rc = 0;
    if (FAILED(shown) || FAILED(IFileOpenDialog_GetResults(dlg, &items)) || FAILED(IShellItemArray_GetCount(items, &count))) goto done;
    /* Without room WideCharToMultiByte would say how much it needs, and write nothing. */
    for (DWORD i = 0; i < count && *got < cap; i++) {
        IShellItem *item = NULL;
        PWSTR path = NULL;
        int n = 0;
        if (FAILED(IShellItemArray_GetItemAt(items, i, &item))) continue;
        if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &path))) {
            n = WideCharToMultiByte(CP_UTF8, 0, path, -1, (LPSTR)out + *got, (int)(cap - *got), NULL, NULL);
            CoTaskMemFree(path);
        }
        IShellItem_Release(item);
        if (n == 0) break;
        *got += (uint64_t)n;
    }
    rc = *got > 0 ? 1 : -1;
done:
    if (folder) IShellItem_Release(folder);
    if (items) IShellItemArray_Release(items);
    if (dlg) IFileOpenDialog_Release(dlg);
    if (SUCCEEDED(com)) CoUninitialize();
    return rc;
}

#elif defined(__APPLE__)

#include <objc/objc.h>
#include <objc/message.h>
#include <objc/runtime.h>

static id get(id object, const char *name) {
    return ((id (*)(id, SEL))objc_msgSend)(object, sel_registerName(name));
}

static void set(id object, const char *name, BOOL value) {
    ((void (*)(id, SEL, BOOL))objc_msgSend)(object, sel_registerName(name), value);
}

/* shortcut: it opens where it last was, not at `start`, and files that do not match `pattern` can be picked too (the app passes over
 * them), upgrade by setting its directory URL and its content types. */
int32_t bl_pick_paths(const uint8_t *start, size_t start_len, const uint8_t *pattern, size_t pattern_len, uint8_t *out, size_t cap, uint64_t *got) {
    (void)start;
    (void)start_len;
    (void)pattern;
    *got = 0;
    id panel = get((id)objc_getClass("NSOpenPanel"), "openPanel");
    if (panel == NULL) return -1;
    set(panel, "setCanChooseFiles:", pattern_len > 0 ? YES : NO);
    set(panel, "setCanChooseDirectories:", pattern_len > 0 ? NO : YES);
    set(panel, "setAllowsMultipleSelection:", pattern_len > 0 ? YES : NO);
    if (((long (*)(id, SEL))objc_msgSend)(panel, sel_registerName("runModal")) != 1) return 0; /* NSModalResponseOK */
    id urls = get(panel, "URLs");
    unsigned long count = ((unsigned long (*)(id, SEL))objc_msgSend)(urls, sel_registerName("count"));
    for (unsigned long i = 0; i < count; i++) {
        id url = ((id (*)(id, SEL, unsigned long))objc_msgSend)(urls, sel_registerName("objectAtIndex:"), i);
        const char *path = ((const char *(*)(id, SEL))objc_msgSend)(get(url, "path"), sel_registerName("UTF8String"));
        size_t n = path ? strlen(path) + 1 : 0;
        if (n == 0 || n > cap - *got) break;
        memcpy(out + *got, path, n);
        *got += (uint64_t)n;
    }
    return *got > 0 ? 1 : -1;
}

#else

int32_t bl_pick_paths(const uint8_t *start, size_t start_len, const uint8_t *pattern, size_t pattern_len, uint8_t *out, size_t cap, uint64_t *got) {
    (void)start;
    (void)start_len;
    (void)pattern;
    (void)pattern_len;
    (void)out;
    (void)cap;
    *got = 0;
    return -1;
}

#endif
