/* The Recomp gives the game its folder read-only. What the plugin opens on "plugins:\" are real files here (s_mods);
 * all other files stay with the Recomp. */
#define FH 0x5D0A0000u
static struct { HANDLE h; HANDLE find; wchar_t path[MAX_PATH]; } s_file[64];
static SRWLOCK s_fileLock = SRWLOCK_INIT;
static HostFn s_real[16];
enum { F_CREATE, F_OPEN, F_READ, F_WRITE, F_CLOSE, F_FLUSH, F_QUERY, F_SET, F_DIR, F_ATTR };

static void Nothing(Ctx *c, u8 *base) { (void)base; c->r3 = 0; }
static u32 ArgAt(Ctx *c, u32 k) { return k ? (u32)c->r4_31[k - 1] : (u32)c->r3; }     /* argument k, 0 - 7 */
static int Mine(Ctx *c) { return ArgAt(c, 0) - FH < 64 ? (int)(ArgAt(c, 0) - FH) : -1; }
static void Io(u32 io, u32 st, u32 info) { if (io) wr32(io, st), wr32(io + 4, info); }

/* the PC's name of a path on plugins: */
static int Path(u32 oa, wchar_t *out)
{
    u32 s = rd32(oa + 4), n = s ? rd16(s) : 0, i, k;
    char p[260];
    if (!s || n < 8 || n > 250) return 0;
    memcpy(p, g_ppc_base + rd32(s + 4), n), p[n] = 0;
    if (_strnicmp(p, "plugins:", 8)) return 0;
    i = 8;
    while (p[i] == '\\' || p[i] == '/') i++;
    if (strstr(p + i, "..") || strchr(p + i, ':')) return 0;
    k = (u32)swprintf(out, MAX_PATH, L"%s\\", s_mods);
    MultiByteToWideChar(1252, 0, p + i, -1, out + k, (int)(MAX_PATH - k));
    for (; out[k]; k++) if (out[k] == L'/') out[k] = L'\\';
    while (k && out[k - 1] == L'\\') out[--k] = 0;
    return 1;
}
static u32 Status(DWORD e)
{
    return e == ERROR_FILE_NOT_FOUND ? 0xC0000034u : e == ERROR_PATH_NOT_FOUND ? 0xC000003Au : e == ERROR_FILE_EXISTS || e == ERROR_ALREADY_EXISTS ? 0xC0000035u :
           e == ERROR_SHARING_VIOLATION ? 0xC0000043u : 0xC0000022u;
}
static u32 Open(u32 out, u32 access, const wchar_t *p, u32 io, u32 disp, u32 opt)
{
    static const DWORD how[6] = {CREATE_ALWAYS, OPEN_EXISTING, CREATE_NEW, OPEN_ALWAYS, TRUNCATE_EXISTING, CREATE_ALWAYS};
    DWORD at = GetFileAttributesW(p), acc = 0;
    HANDLE h;
    u32 i;
    if (disp > 5) return 0xC000000Du;
    i = (u32)wcslen(p);
    if (i > 4 && !_wcsicmp(p + i - 4, L".xwb")) return 0xC0000034u;     /* the game reads these itself: from its own folder (game\\DOA4Mods) */
    if (opt & 1) {
        if (at == INVALID_FILE_ATTRIBUTES && (disp == 1 || !CreateDirectoryW(p, NULL))) return Status(disp == 1 ? ERROR_FILE_NOT_FOUND : GetLastError());
        if (at != INVALID_FILE_ATTRIBUTES && !(at & FILE_ATTRIBUTE_DIRECTORY)) return 0xC0000103u;
    } else if (at != INVALID_FILE_ATTRIBUTES && at & FILE_ATTRIBUTE_DIRECTORY) return 0xC00000BAu;
    if (access & 0x80000000u || access & 1) acc |= GENERIC_READ;
    if (access & 0x40000000u || access & 6) acc |= GENERIC_WRITE;
    if (access & 0x10000000u) acc = GENERIC_READ | GENERIC_WRITE;
    if (access & 0x00010000u) acc |= DELETE;
    if (!acc) acc = GENERIC_READ;
    h = opt & 1 ? CreateFileW(p, GENERIC_READ, 7, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL) : CreateFileW(p, acc, 7, NULL, how[disp], FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return Status(GetLastError());
    AcquireSRWLockExclusive(&s_fileLock);
    for (i = 0; i < 64 && s_file[i].h; i++) {}
    if (i < 64) s_file[i].h = h, s_file[i].find = NULL, wcscpy(s_file[i].path, p);
    ReleaseSRWLockExclusive(&s_fileLock);
    if (i == 64) return CloseHandle(h), 0xC000009Au;
    wr32(out, FH + i), Io(io, 0, at == INVALID_FILE_ATTRIBUTES ? 2 : 1);
    return 0;
}
static void MyCreate(Ctx *c, u8 *base)
{
    wchar_t p[MAX_PATH];
    if (!Path(ArgAt(c, 2), p)) { s_real[F_CREATE](c, base); return; }
    c->r3 = (u64)(s64)(s32)Open(ArgAt(c, 0), ArgAt(c, 1), p, ArgAt(c, 3), ArgAt(c, 7), rd32((u32)c->r1 + 0x54));
}
static void MyOpen(Ctx *c, u8 *base)
{
    wchar_t p[MAX_PATH];
    if (!Path(ArgAt(c, 2), p)) { s_real[F_OPEN](c, base); return; }
    c->r3 = (u64)(s64)(s32)Open(ArgAt(c, 0), ArgAt(c, 1), p, ArgAt(c, 3), 1, ArgAt(c, 5));
}
static void Transfer(Ctx *c, u8 *base, int wr)      /* h, event, apc, context, io, buffer, length, offset */
{
    int i = Mine(c);
    u32 io = ArgAt(c, 4), at = ArgAt(c, 7);
    OVERLAPPED o;
    DWORD n = 0;
    BOOL ok;
    if (i < 0) { s_real[wr ? F_WRITE : F_READ](c, base); return; }
    memset(&o, 0, sizeof o);
    if (at) o.OffsetHigh = rd32(at), o.Offset = rd32(at + 4);
    if (at && o.OffsetHigh == 0xFFFFFFFFu) at = 0;
    {   /* the pages of the console's memory must be there before the file is read into them */
        volatile u8 *p = g_ppc_base + ArgAt(c, 5);
        u32 k, len = ArgAt(c, 6);
        for (k = 0; k < len; k += 4096) (void)p[k];
    }
    ok = wr ? WriteFile(s_file[i].h, g_ppc_base + ArgAt(c, 5), ArgAt(c, 6), &n, at ? &o : NULL) : ReadFile(s_file[i].h, g_ppc_base + ArgAt(c, 5), ArgAt(c, 6), &n, at ? &o : NULL);
    if (!wr && !n && ArgAt(c, 6)) c->r3 = (u64)(s64)(s32)0xC0000011u;       /* the end */
    else c->r3 = ok ? 0 : (u64)(s64)(s32)0xC0000185u;
    Io(io, (u32)c->r3, n);
}
static void MyRead(Ctx *c, u8 *base) { Transfer(c, base, 0); }
static void MyWrite(Ctx *c, u8 *base) { Transfer(c, base, 1); }
static void MyClose(Ctx *c, u8 *base)
{
    int i = Mine(c);
    if (i < 0) { s_real[F_CLOSE](c, base); return; }
    if (s_file[i].find) FindClose(s_file[i].find);
    CloseHandle(s_file[i].h), s_file[i].find = NULL;
    MemoryBarrier();
    s_file[i].h = NULL, c->r3 = 0;
}
static void MyFlush(Ctx *c, u8 *base)
{
    int i = Mine(c);
    if (i < 0) { s_real[F_FLUSH](c, base); return; }
    FlushFileBuffers(s_file[i].h), Io(ArgAt(c, 1), 0, 0), c->r3 = 0;
}
static void WrTime(u32 a, FILETIME t) { wr32(a, t.dwHighDateTime), wr32(a + 4, t.dwLowDateTime); }
static void MyQuery(Ctx *c, u8 *base)               /* h, io, buffer, length, class */
{
    int i = Mine(c);
    u32 b = ArgAt(c, 2), k = ArgAt(c, 4), n;
    BY_HANDLE_FILE_INFORMATION f;
    if (i < 0) { s_real[F_QUERY](c, base); return; }
    GetFileInformationByHandle(s_file[i].h, &f);
    n = k == 34 ? 56 : k == 5 ? 24 : 0;
    if (!n || ArgAt(c, 3) < n - (k == 5 ? 2 : 0)) { c->r3 = (u64)(s64)(s32)0xC0000003u; return; }
    Ppc_Fill(b, 0, n - (k == 5 ? 2 : 0));
    if (k == 34) {
        WrTime(b, f.ftCreationTime), WrTime(b + 8, f.ftLastAccessTime), WrTime(b + 16, f.ftLastWriteTime), WrTime(b + 24, f.ftLastWriteTime);
        wr32(b + 32, f.nFileSizeHigh), wr32(b + 36, f.nFileSizeLow), wr32(b + 40, f.nFileSizeHigh), wr32(b + 44, f.nFileSizeLow);
        wr32(b + 48, f.dwFileAttributes & 0x37);
    } else {
        wr32(b, f.nFileSizeHigh), wr32(b + 4, f.nFileSizeLow), wr32(b + 8, f.nFileSizeHigh), wr32(b + 12, f.nFileSizeLow);
        wr32(b + 16, 1), wr8(b + 21, (f.dwFileAttributes & 0x10) != 0);
    }
    Io(ArgAt(c, 1), 0, n), c->r3 = 0;
}
static void MySet(Ctx *c, u8 *base)
{
    int i = Mine(c);
    u32 b = ArgAt(c, 2), k = ArgAt(c, 4);
    BOOL ok = FALSE;
    if (i < 0) { s_real[F_SET](c, base); return; }
    if (k == 13) {
        FILE_DISPOSITION_INFO d;
        d.DeleteFile = rd8(b);
        ok = SetFileInformationByHandle(s_file[i].h, FileDispositionInfo, &d, sizeof d);
    } else if (k == 20) {
        FILE_END_OF_FILE_INFO d;
        d.EndOfFile.QuadPart = (s64)rd64(b);
        ok = SetFileInformationByHandle(s_file[i].h, FileEndOfFileInfo, &d, sizeof d);
    } else Log("NtSetInformationFile: class %u", k);
    c->r3 = ok ? 0 : (u64)(s64)(s32)0xC0000022u, Io(ArgAt(c, 1), (u32)c->r3, 0);
}
static void MyDir(Ctx *c, u8 *base)                 /* h, event, apc, context, io, buffer, length, mask */
{
    int i = Mine(c);
    u32 b = ArgAt(c, 5), n;
    WIN32_FIND_DATAW d;
    char name[MAX_PATH];
    if (i < 0) { s_real[F_DIR](c, base); return; }
    for (;;) {
        BOOL ok;
        if (!s_file[i].find) {
            wchar_t p[MAX_PATH + 2];
            swprintf(p, MAX_PATH, L"%s\\*", s_file[i].path);
            s_file[i].find = FindFirstFileW(p, &d), ok = s_file[i].find != INVALID_HANDLE_VALUE;
            if (!ok) s_file[i].find = NULL;
        } else ok = FindNextFileW(s_file[i].find, &d);
        if (!ok) { c->r3 = (u64)(s64)(s32)0x80000006u, Io(ArgAt(c, 4), 0x80000006u, 0); return; }
        n = (u32)WideCharToMultiByte(1252, 0, d.cFileName, -1, name, MAX_PATH, NULL, NULL);
        if (n && strcmp(name, ".") && strcmp(name, "..") && 0x40 + n <= ArgAt(c, 6)) break;
    }
    n--;
    Ppc_Fill(b, 0, 0x40);
    WrTime(b + 8, d.ftCreationTime), WrTime(b + 16, d.ftLastAccessTime), WrTime(b + 24, d.ftLastWriteTime), WrTime(b + 32, d.ftLastWriteTime);
    wr32(b + 0x28, d.nFileSizeHigh), wr32(b + 0x2C, d.nFileSizeLow), wr32(b + 0x30, d.nFileSizeHigh), wr32(b + 0x34, d.nFileSizeLow);
    wr32(b + 0x38, d.dwFileAttributes & 0x10 ? 0x10 : 0x80), wr32(b + 0x3C, n), wrn(b + 0x40, (const u8 *)name, n);
    Io(ArgAt(c, 4), 0, 0x40 + n), c->r3 = 0;
}
static void MyAttr(Ctx *c, u8 *base)
{
    wchar_t p[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA f;
    u32 b = ArgAt(c, 1);
    if (!Path(ArgAt(c, 0), p)) { s_real[F_ATTR](c, base); return; }
    if (!GetFileAttributesExW(p, GetFileExInfoStandard, &f)) { c->r3 = (u64)(s64)(s32)Status(GetLastError()); return; }
    WrTime(b, f.ftCreationTime), WrTime(b + 8, f.ftLastAccessTime), WrTime(b + 16, f.ftLastWriteTime), WrTime(b + 24, f.ftLastWriteTime);
    wr32(b + 32, f.nFileSizeHigh), wr32(b + 36, f.nFileSizeLow), wr32(b + 40, f.nFileSizeHigh), wr32(b + 44, f.nFileSizeLow), wr32(b + 48, f.dwFileAttributes & 0x37);
    c->r3 = 0;
}

static HostFn FileHook(const char *name, HostFn real)
{
    static const struct { const char *name; int k; HostFn fn; } T[] = {
        {"NtCreateFile", F_CREATE, MyCreate}, {"NtOpenFile", F_OPEN, MyOpen}, {"NtReadFile", F_READ, MyRead}, {"NtWriteFile", F_WRITE, MyWrite},
        {"NtClose", F_CLOSE, MyClose}, {"NtFlushBuffersFile", F_FLUSH, MyFlush}, {"NtQueryInformationFile", F_QUERY, MyQuery},
        {"NtSetInformationFile", F_SET, MySet}, {"NtQueryDirectoryFile", F_DIR, MyDir}, {"NtQueryFullAttributesFile", F_ATTR, MyAttr}};
    u32 i;
    for (i = 0; real && i < sizeof T / sizeof T[0]; i++) if (!strcmp(name, T[i].name)) return s_real[T[i].k] = real, T[i].fn;
    return real;
}

/* folder.txt: the folder that has DOA4Mods in it */
static void ModsFolder(void)
{
    wchar_t p[MAX_PATH];
    char b[1024];
    FILE *f;
    size_t n = 0;
    wcscpy(s_mods, s_dir);
    swprintf(p, MAX_PATH, L"%s\\folder.txt", s_dir);
    if ((f = _wfopen(p, L"rb")) != NULL) n = fread(b, 1, sizeof b - 1, f), fclose(f);
    b[n] = 0, b[strcspn(b, "\r\n")] = 0;
    if (b[0] && MultiByteToWideChar(CP_UTF8, 0, b, -1, p, MAX_PATH) && GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) wcscpy(s_mods, p);
    while ((n = wcslen(s_mods)) != 0 && s_mods[n - 1] == L'\\') s_mods[n - 1] = 0;
}
