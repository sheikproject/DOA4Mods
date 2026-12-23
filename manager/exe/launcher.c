/* DOA4ModManager.exe: one file with everything the mod manager needs (its own Python, the preview
 * program). The packed files follow the program itself (tools/build_manager_exe.py); the first start
 * unpacks them to %LOCALAPPDATA%\DOA4ModManager\<their checksum>, every start checks they are all there. */
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <compressapi.h>
#include <stdio.h>

typedef struct { char magic[8]; unsigned __int64 packed, plain, sum; } Tail;
static HWND s_wnd;

static int stop(const wchar_t *what)
{
    wchar_t t[600];
    DWORD e = GetLastError();
    _snwprintf_s(t, 600, _TRUNCATE, L"%s\n\n(Windows error %u)", what, e);
    if (s_wnd) DestroyWindow(s_wnd);
    if (!GetEnvironmentVariableW(L"DOA4MM_QUIET", NULL, 0)) MessageBoxW(NULL, t, L"DOA4 Mod Manager", MB_ICONERROR);
    return 1;
}

static void working(void)
{
    MSG m;
    if (!s_wnd) {
        int w = 420, h = 110;
        s_wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_DLGMODALFRAME, L"STATIC", L"\r\nDOA4 Mod Manager is getting ready.\r\nThis is only done once.",
                                WS_POPUP | WS_VISIBLE | WS_BORDER | SS_CENTER, (GetSystemMetrics(SM_CXSCREEN) - w) / 2,
                                (GetSystemMetrics(SM_CYSCREEN) - h) / 2, w, h, NULL, NULL, NULL, NULL);
        SendMessageW(s_wnd, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
        UpdateWindow(s_wnd);
    }
    while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) TranslateMessage(&m), DispatchMessageW(&m);
}

/* the list in front of the files: u32 count, then per file u32 size, u16 length of its name, the name (utf-8) */
static BOOL each(const wchar_t *dir, const BYTE *list, const BYTE *data, BOOL write)
{
    DWORD n = *(const DWORD *)list, i, size, done;
    const BYTE *p = list + 4;
    wchar_t path[1024];
    for (i = 0; i < n; i++) {
        WORD len;
        int at = swprintf_s(path, 1024, L"%s\\", dir), k;
        memcpy(&size, p, 4), memcpy(&len, p + 4, 2);
        k = MultiByteToWideChar(CP_UTF8, 0, (const char *)p + 6, len, path + at, 1023 - at);
        path[at + k] = 0;
        p += 6 + len;
        if (write) {
            HANDLE f;
            BOOL ok;
            for (k = at; path[k]; k++) if (path[k] == L'\\') path[k] = 0, CreateDirectoryW(path, NULL), path[k] = L'\\';
            f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
            if (f == INVALID_HANDLE_VALUE) return FALSE;
            ok = WriteFile(f, data, size, &done, NULL) && done == size;
            CloseHandle(f);
            if (!ok) return FALSE;
            data += size;
            if (!(i & 15)) working();
        } else {
            WIN32_FILE_ATTRIBUTE_DATA a;
            if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a) || a.nFileSizeLow != size) return FALSE;
        }
    }
    return TRUE;
}

static BOOL all_there(const wchar_t *dir)
{
    wchar_t path[1024];
    HANDLE f;
    DWORD size, got;
    BYTE *b;
    BOOL ok;
    swprintf_s(path, 1024, L"%s\\files.lst", dir);
    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    size = GetFileSize(f, NULL);
    b = (BYTE *)calloc(1, size + 8);
    ok = b && size > 4 && ReadFile(f, b, size, &got, NULL) && got == size && each(dir, b, NULL, FALSE);
    CloseHandle(f);
    free(b);
    return ok;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, wchar_t *args, int show)
{
    wchar_t me[1024], near_[1024], home[1024], dir[1024], cmd[8192], *s;
    HANDLE f, map, one;
    const BYTE *view;
    LARGE_INTEGER len;
    Tail tail;
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi;
    DWORD code = 0;
    (void)inst, (void)prev, (void)show;
    GetModuleFileNameW(NULL, me, 1024);
    wcscpy_s(near_, 1024, me);
    if ((s = wcsrchr(near_, L'\\')) != NULL) *s = 0;
    f = CreateFileW(me, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE || !GetFileSizeEx(f, &len) || (map = CreateFileMappingW(f, NULL, PAGE_READONLY, 0, 0, NULL)) == NULL ||
        (view = (const BYTE *)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0)) == NULL)
        return stop(L"The program cannot read itself.");
    memcpy(&tail, view + len.QuadPart - sizeof tail, sizeof tail);
    if (memcmp(tail.magic, "D4MMPACK", 8) || tail.packed + sizeof tail > (unsigned __int64)len.QuadPart)
        return stop(L"This file is damaged or was not downloaded completely. Get it again.");
    if (!GetEnvironmentVariableW(L"DOA4MM_HOME", home, 1000)) {
        if (!GetEnvironmentVariableW(L"LOCALAPPDATA", home, 900)) return stop(L"Windows has no folder for the program's files.");
        wcscat_s(home, 1024, L"\\DOA4ModManager");
    }
    CreateDirectoryW(home, NULL);
    swprintf_s(dir, 1024, L"%s\\%016llx", home, tail.sum);
    one = CreateMutexW(NULL, FALSE, L"DOA4ModManagerUnpack");   /* two starts at once: the second waits */
    WaitForSingleObject(one, 120000);
    if (!all_there(dir)) {
        const BYTE *src = view + len.QuadPart - sizeof tail - tail.packed;
        unsigned __int64 sum = 14695981039346656037ull, i;
        DECOMPRESSOR_HANDLE d;
        SIZE_T out = 0;
        BYTE *b;
        DWORD list, w;
        wchar_t path[1024];
        working();
        for (i = 0; i < tail.packed; i++) sum = (sum ^ src[i]) * 1099511628211ull;
        if (sum != tail.sum) return stop(L"This file is damaged. Get it again.");
        b = (BYTE *)VirtualAlloc(NULL, (SIZE_T)tail.plain, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!b || !CreateDecompressor(COMPRESS_ALGORITHM_LZMS, NULL, &d)) return stop(L"Not enough memory to unpack the program.");
        if (!Decompress(d, src, (SIZE_T)tail.packed, b, (SIZE_T)tail.plain, &out) || out != tail.plain)
            return stop(L"The program could not be unpacked.");
        CloseDecompressor(d);
        CreateDirectoryW(dir, NULL);
        memcpy(&list, b, 4);   /* the list's size, the list, the files */
        if (!each(dir, b + 4, b + 4 + list, TRUE)) return stop(L"The program's files could not be written (is the disk full, or did an antivirus program stop it?).");
        swprintf_s(path, 1024, L"%s\\files.lst", dir);
        f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        if (f == INVALID_HANDLE_VALUE || !WriteFile(f, b + 4, list, &w, NULL)) return stop(L"The program's files could not be written.");
        CloseHandle(f);
        VirtualFree(b, 0, MEM_RELEASE);
        if (!all_there(dir)) return stop(L"Some of the program's files are gone again. An antivirus program may have taken them away.");
    }
    ReleaseMutex(one);
    UnmapViewOfFile(view), CloseHandle(map);
    SetEnvironmentVariableW(L"DOA4MM_HOME", home);
    SetEnvironmentVariableW(L"DOA4MM_NEAR", near_);
    SetEnvironmentVariableW(L"DOA4MM_EXE", me);
    swprintf_s(cmd, 8192, L"\"%s\\python\\pythonw.exe\" -B \"%s\\app\\start.py\" %s", dir, dir, args);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, near_, &si, &pi)) return stop(L"The program could not be started.");
    if (s_wnd) {
        WaitForInputIdle(pi.hProcess, 8000);
        DestroyWindow(s_wnd);
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    return (int)code;
}
