// SPDX-License-Identifier: GPL-3.0-or-later
/* installer.c - "NAME-Setup.exe" for players: asks for the player's own game file, then builds the game from it on this
 * computer and installs it for this user, without administrator rights. It contains this repository's files and the portable
 * Python (made by tools/make_installer.py), nothing of the game. The work itself is done by tools/setup.py.
 *
 * Usage: Setup.exe                                                      with windows
 *        Setup.exe --quiet FILE [--to DIR] [--no-shortcuts]             without; the exit code tells: 0 good
 *        Setup.exe --uninstall DIR [--quiet]                            what Windows' list of apps calls
 *
 * With PORTABLE it is the one program of the .zip for launchers: it builds the game at the first start, into a folder
 * "data" beside itself (or --data DIR, or RECOMPLAUNCHER_DATA), and after that just runs it. Nothing is installed.
 *        NAME.exe [--data DIR] [--game FILE]                            builds it if needed, then plays
 *        NAME.exe --prepare --game FILE [--data DIR]                    builds only, without windows, for a launcher */
#define COBJMACROS
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <stdbool.h>
#include <stdio.h>
#include <wchar.h>
#include "../host/dialog.h"
#include "installer_config.h"                       /* TITLE, NAME, KINDS, FILTER, VERSION */

enum { LONG_PATH = 1024, DONE = 0, FAILED = 1, NOT_FOUND = 3, CANCELLED = 4 };
#define REG_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\StrikeSeries64-" NAME

static wchar_t work[LONG_PATH], target[LONG_PATH], source[LONG_PATH], self[LONG_PATH];
static bool quiet, shortcuts = true;
#ifdef PORTABLE
static bool prepare;
static wchar_t extra[LONG_PATH];                  /* options for the game itself */
static const wchar_t *const program[] = {PROGRAMS};
#endif

/* what the working thread tells the window */
static CRITICAL_SECTION lock;
static int percent, result;
static wchar_t text[300], why[1200], first[64];
static volatile LONG ended, cancel;
static HANDLE job;

#ifdef PORTABLE
static void say(const wchar_t *w)                   /* to the launcher */
{
    char s[2000];
    DWORD n = (DWORD)WideCharToMultiByte(CP_UTF8, 0, w, -1, s, sizeof s, NULL, NULL);
    if (n) WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n - 1, &n, NULL);
}
#endif

static void status(int p, const wchar_t *t)
{
    EnterCriticalSection(&lock);
    if (p >= 0) percent = p;
    if (t) lstrcpynW(text, t, ARRAYSIZE(text));
    LeaveCriticalSection(&lock);
#ifdef PORTABLE
    if (prepare) {
        wchar_t w[400];
        swprintf(w, 400, L"progress %.2f %ls\n", percent / 100.0, text);
        say(w);
    }
#endif
}

static void reason(const wchar_t *t)
{
    EnterCriticalSection(&lock);
    lstrcpynW(why, t, ARRAYSIZE(why));
    LeaveCriticalSection(&lock);
}

static void in(wchar_t *out, const wchar_t *dir, const wchar_t *name) { swprintf(out, LONG_PATH, L"%ls\\%ls", dir, name); }

/* a folder of this program's own, with all in it; links are removed, not followed */
static void remove_tree(const wchar_t *dir)
{
    wchar_t p[LONG_PATH];
    WIN32_FIND_DATAW f;
    HANDLE h;
    in(p, dir, L"*");
    if ((h = FindFirstFileW(p, &f)) != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L"..")) continue;
            in(p, dir, f.cFileName);
            if (f.dwFileAttributes & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL);
            if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW(p);
            else if (f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) RemoveDirectoryW(p);
            else remove_tree(p);
        } while (FindNextFileW(h, &f));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}

static bool put(int id, const wchar_t *path)        /* a file carried in this program */
{
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(id), RT_RCDATA);
    HGLOBAL g = r ? LoadResource(NULL, r) : NULL;
    DWORD n = r ? SizeofResource(NULL, r) : 0, k = 0;
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    bool ok = g && f != INVALID_HANDLE_VALUE && WriteFile(f, LockResource(g), n, &k, NULL) && k == n;
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    return ok;
}

static void line(char *s, HANDLE log)
{
    wchar_t w[1200];
    DWORD k;
    size_t n = strcspn(s, "\r\n");
    s[n] = 0;
    if (!*s) return;
    WriteFile(log, s, (DWORD)n, &k, NULL);
    WriteFile(log, "\r\n", 2, &k, NULL);
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, ARRAYSIZE(w));
    w[ARRAYSIZE(w) - 1] = 0;
    if (!strncmp(s, "@progress ", 10)) {
        wchar_t *t;
        int p = (int)wcstol(w + 10, &t, 10);
        status(p, *t ? t + 1 : t);
    } else if (!strncmp(s, "@game ", 6)) {          /* the title comes after the program's name */
        wchar_t *t = wcschr(w + 6, L' '), link[LONG_PATH], exe[LONG_PATH], ico[LONG_PATH], *dir;
        static const KNOWNFOLDERID *const where[] = {&FOLDERID_Programs, &FOLDERID_Desktop};
        int i;
        if (!t) return;
        *t++ = 0;
        swprintf(exe, LONG_PATH, L"%ls\\%ls.exe", target, w + 6);
        swprintf(ico, LONG_PATH, L"%ls\\%ls.ico", target, w + 6);
        if (!*first) lstrcpynW(first, w + 6, ARRAYSIZE(first));
        for (i = 0; shortcuts && i < 2; i++) {
            IShellLinkW *l;
            IPersistFile *pf;
            if (FAILED(SHGetKnownFolderPath(where[i], KF_FLAG_CREATE, NULL, &dir))) continue;
            swprintf(link, LONG_PATH, L"%ls\\%ls.lnk", dir, t);
            CoTaskMemFree(dir);
            if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&l))) continue;
            IShellLinkW_SetPath(l, exe);
            IShellLinkW_SetWorkingDirectory(l, target);
            if (PathFileExistsW(ico)) IShellLinkW_SetIconLocation(l, ico, 0);
            if (SUCCEEDED(IShellLinkW_QueryInterface(l, &IID_IPersistFile, (void **)&pf))) {
                IPersistFile_Save(pf, link, TRUE);
                IPersistFile_Release(pf);
            }
            IShellLinkW_Release(l);
        }
    } else if (*s != '@') reason(w);                /* the last thing said is why it ended */
}

/* runs a program without a window; its output goes to line() and the log */
static int run(const wchar_t *cmd, const wchar_t *dir)
{
    wchar_t c[4 * LONG_PATH], p[LONG_PATH];
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    STARTUPINFOW si = {.cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES};
    PROCESS_INFORMATION pi;
    HANDLE r, w, log;
    char buf[4096];
    size_t have = 0;
    DWORD n, code = 1;
    if (cancel || !CreatePipe(&r, &w, &sa, 0)) return 1;
    SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);
    si.hStdOutput = si.hStdError = w;
    si.hStdInput = NULL;
    in(p, work, L"setup.log");
    log = CreateFileW(p, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    lstrcpynW(c, cmd, ARRAYSIZE(c));
    if (!CreateProcessW(NULL, c, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, dir, &si, &pi)) {
        swprintf(p, LONG_PATH, L"A program could not be started (error %lu).", GetLastError());
        reason(p);
        CloseHandle(r); CloseHandle(w); CloseHandle(log);
        return 1;
    }
    AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(w);
    while (ReadFile(r, buf + have, (DWORD)(sizeof buf - 1 - have), &n, NULL) && n) {
        char *s = buf, *e;
        have += n;
        buf[have] = 0;
        while ((e = strchr(s, '\n'))) { *e = 0; line(s, log); s = e + 1; }
        have = strlen(s);
        memmove(buf, s, have + 1);
        if (have > sizeof buf - 2) { line(buf, log); have = 0; }
    }
    if (have) line(buf, log);
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(r); CloseHandle(log); CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return (int)code;
}

static bool unpack(int id, const wchar_t *name)
{
    wchar_t p[LONG_PATH], c[2 * LONG_PATH], sys[MAX_PATH];
    in(p, work, name);
    remove_tree(p);
    if (!CreateDirectoryW(p, NULL)) { reason(L"The working folder cannot be written."); return false; }
    in(p, work, L"unpack.zip");
    if (!put(id, p)) { reason(L"The working folder cannot be written."); return false; }
    GetSystemDirectoryW(sys, MAX_PATH);
    swprintf(c, ARRAYSIZE(c), L"\"%ls\\tar.exe\" -xf unpack.zip -C %ls", sys, name);
    return run(c, work) == 0 && DeleteFileW(p);
}

static void registry(void)
{
    HKEY k;
    wchar_t v[2 * LONG_PATH + 40];
    DWORD one = 1;
#define VALUE(name) RegSetValueExW(k, name, 0, REG_SZ, (const BYTE *)v, (DWORD)(wcslen(v) + 1) * 2)
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_KEY, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL)) return;
    lstrcpynW(v, TITLE L" 64bit", ARRAYSIZE(v)); VALUE(L"DisplayName");
    lstrcpynW(v, VERSION, ARRAYSIZE(v)); VALUE(L"DisplayVersion");
    lstrcpynW(v, target, ARRAYSIZE(v)); VALUE(L"InstallLocation");
    swprintf(v, ARRAYSIZE(v), L"\"%ls\\Uninstall.exe\" --uninstall \"%ls\"", target, target); VALUE(L"UninstallString");
    swprintf(v, ARRAYSIZE(v), L"%ls\\%ls.ico", target, first); if (PathFileExistsW(v)) VALUE(L"DisplayIcon");
    RegSetValueExW(k, L"NoModify", 0, REG_DWORD, (const BYTE *)&one, 4);
    RegSetValueExW(k, L"NoRepair", 0, REG_DWORD, (const BYTE *)&one, 4);
    RegCloseKey(k);
}

static int install(void)
{
    wchar_t c[4 * LONG_PATH], p[LONG_PATH];
    int r;
    ULARGE_INTEGER room;
    status(0, L"Preparing");
    reason(L"");
    SHCreateDirectoryExW(NULL, work, NULL);
    in(p, work, L"setup.log");
    DeleteFileW(p);
    if (GetDiskFreeSpaceExW(work, &room, NULL, NULL) && room.QuadPart < (ULONGLONG)NEED_MB << 20) {
        swprintf(c, ARRAYSIZE(c), L"There is not enough room on the disk: %d MB must be free while it is installed.", NEED_MB);
        reason(c);
        return FAILED;
    }
    in(p, work, L"python\\python.exe");
    if (!PathFileExistsW(p) && !unpack(2, L"python")) return FAILED;
    in(p, work, L"python\\python314._pth");         /* without it Python behaves as an installed one */
    DeleteFileW(p);
    in(p, work, L"app\\tools\\external");           /* a second try goes on with what was downloaded */
    in(c, work, L"external");
    MoveFileW(p, c);
    if (!unpack(1, L"app")) return FAILED;
    MoveFileW(c, p);
    status(1, L"Looking at your game file");
    swprintf(c, ARRAYSIZE(c), L"\"%ls\\python\\python.exe\" -u app\\tools\\setup.py install \"%ls\" \"%ls\"", work, source, target);
    if ((r = run(c, work)) != 0) return r == NOT_FOUND ? NOT_FOUND : FAILED;
    in(p, target, L"Uninstall.exe");
#ifndef PORTABLE
    if (lstrcmpiW(p, self)) CopyFileW(self, p, FALSE);
#endif
    if (shortcuts) registry();
    status(99, L"Tidying up");
    remove_tree(work);
    status(100, L"Done");
    return DONE;
}

static DWORD WINAPI worker(void *arg)
{
    (void)arg;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    result = install();
    if (cancel) result = CANCELLED;
    CoUninitialize();
    InterlockedExchange(&ended, 1);
    return 0;
}

/* ---- windows */
static const DialogButton CLOSE[] = {{IDCANCEL, L"Close", NULL}};

static int box(const wchar_t *head, const wchar_t *body, const DialogButton *b, int n, int none, const wchar_t *icon)
{
    Dialog d = {.title = TITLE L" 64bit", .head = head, .body = body, .button = b, .buttons = n, .cancel = none, .icon = icon};
    return dialog(&d);
}

static bool busy(int *p, wchar_t *t, int size)
{
    EnterCriticalSection(&lock);
    *p = min(max(percent, 0), 100);
    lstrcpynW(t, cancel ? L"Stopping" : text, size);
    LeaveCriticalSection(&lock);
    return ended;
}

static bool stop(HWND h)
{
    static const DialogButton b[] = {{IDNO, L"Go on", NULL}, {IDYES, L"Stop", NULL}};
    Dialog d = {.title = TITLE L" 64bit", .head = L"Stop the installation?", .button = b, .buttons = 2, .cancel = IDNO, .icon = (LPCWSTR)IDI_QUESTION, .owner = h};
    if (!cancel && dialog(&d) == IDYES && !ended) {
        InterlockedExchange(&cancel, 1);
        TerminateJobObject(job, 1);
    }
    return false;                                   /* it closes when the work has ended */
}

static void work_window(void)
{
    static const DialogButton b[] = {{IDCANCEL, L"Cancel", NULL}};
    Dialog d = {.title = TITLE L" 64bit", .head = L"Installing " TITLE, .body = L"Preparing", .button = b, .buttons = 1, .cancel = IDCANCEL,
                .foot = L"This takes some minutes. You can go on using the computer.", .poll = busy, .leave = stop};
    HANDLE th;
    ended = cancel = 0;
    th = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    dialog(&d);
    WaitForSingleObject(th, INFINITE);
    CloseHandle(th);
}

static bool choose(bool folder)
{
    static const COMDLG_FILTERSPEC kinds[] = {{L"Game files", FILTER}, {L"All files", L"*.*"}};
    IFileOpenDialog *d;
    IShellItem *i;
    PWSTR p;
    DWORD o;
    bool ok = false;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d))) return false;
    IFileOpenDialog_GetOptions(d, &o);
    IFileOpenDialog_SetOptions(d, o | FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    IFileOpenDialog_SetTitle(d, folder ? L"The folder with your copy of " TITLE : L"Your copy of " TITLE);
    if (!folder) IFileOpenDialog_SetFileTypes(d, 2, kinds);
    if (SUCCEEDED(IFileOpenDialog_Show(d, NULL)) && SUCCEEDED(IFileOpenDialog_GetResult(d, &i))) {
        if (SUCCEEDED(IShellItem_GetDisplayName(i, SIGDN_FILESYSPATH, &p))) { lstrcpynW(source, p, LONG_PATH); CoTaskMemFree(p); ok = true; }
        IShellItem_Release(i);
    }
    IFileOpenDialog_Release(d);
    /* "D:\" would end the quoted argument with \" */
    if (ok && source[wcslen(source) - 1] == L'\\') wcscat(source, L".");
    return ok;
}

static int windows(void)
{
    enum { PICK = 100, FOLDER, PLAY, AGAIN, LOG };
    static const DialogButton ask[] = {
        {PICK, L"Choose my game file", L"If you know where it is"}, {FOLDER, L"Search a folder for it", L"For example your Downloads folder"},
        {IDCANCEL, L"Cancel", NULL}};
    static const DialogButton good[] = {{PLAY, L"Play now", L""}, {IDCANCEL, L"Close", NULL}};
    static const DialogButton bad[] = {{AGAIN, L"Try again", L"What was downloaded is kept"}, {LOG, L"Show the details", L""}, {IDCANCEL, L"Close", NULL}};
    const wchar_t *head = L"Install " TITLE;
    const wchar_t *body = L"You need your own copy of the game: " KINDS L"\n\nThe game is then built from it on this computer. About "
                          L"210 MB are downloaded for that, and removed afterwards.";
    wchar_t t[2000];
    int b;
    for (;;) {
        b = box(head, body, ask, 3, IDCANCEL, NULL);
        if (b != PICK && b != FOLDER) return CANCELLED;
        if (!choose(b == FOLDER)) continue;
        for (;;) {
            work_window();
            if (result != FAILED) break;
            swprintf(t, ARRAYSIZE(t), L"%ls", *why ? why : L"Something went wrong.");
            b = box(L"The installation did not finish", t, bad, 3, IDCANCEL, (LPCWSTR)IDI_ERROR);
            if (b == LOG) { in(t, work, L"setup.log"); ShellExecuteW(NULL, L"open", L"notepad.exe", t, NULL, SW_SHOWNORMAL); return FAILED; }
            if (b != AGAIN) return FAILED;
        }
        if (result == CANCELLED) { remove_tree(work); return CANCELLED; }
        if (result == DONE) break;
        head = L"That is not the game file";
        body = L"This file or folder does not hold the version that is needed: " KINDS L"\n\nOther versions of the game do not work.";
    }
#ifdef PORTABLE
    return DONE;
#endif
    if (box(TITLE L" is ready", L"You find it on the desktop and in the Start menu. In the game, F1 shows the settings and keys."
            L"\n\nIf you play from a CD image, leave that file where it is.", good, 2, IDCANCEL, NULL) == PLAY) {
        swprintf(t, ARRAYSIZE(t), L"%ls\\%ls.exe", target, first);
        ShellExecuteW(NULL, L"open", t, NULL, target, SW_SHOWNORMAL);
    }
    return DONE;
}

/* ---- the way out: only files named in installed.txt; settings, saved games and the player's own files stay */
static void unlink_in(const KNOWNFOLDERID *where)
{
    static const wchar_t *const title[] = {TITLE L" 64bit", TITLE L" 64bit (Genesis)"};
    wchar_t p[LONG_PATH], to[LONG_PATH], *dir;
    IShellLinkW *l;
    IPersistFile *pf;
    int i;
    if (FAILED(SHGetKnownFolderPath(where, 0, NULL, &dir))) return;
    for (i = 0; i < 2; i++) {
        swprintf(p, LONG_PATH, L"%ls\\%ls.lnk", dir, title[i]);
        to[0] = 0;
        if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&l))) continue;
        if (SUCCEEDED(IShellLinkW_QueryInterface(l, &IID_IPersistFile, (void **)&pf))) {
            if (SUCCEEDED(IPersistFile_Load(pf, p, STGM_READ))) IShellLinkW_GetPath(l, to, LONG_PATH, NULL, 0);
            IPersistFile_Release(pf);
        }
        IShellLinkW_Release(l);
        if (*to && !_wcsnicmp(to, target, wcslen(target))) DeleteFileW(p);          /* ours, not one of the same name */
    }
    CoTaskMemFree(dir);
}

static int uninstall(void)
{
    static const DialogButton yes_no[] = {{IDYES, L"Remove", NULL}, {IDNO, L"Keep", NULL}};
    wchar_t p[LONG_PATH], w[300];
    char s[600];
    FILE *f;
    in(p, target, L"installed.txt");
    if (!(f = _wfopen(p, L"rb"))) {
        if (!quiet) box(TITLE L" was not found", target, CLOSE, 1, IDCANCEL, (LPCWSTR)IDI_WARNING);
        return FAILED;
    }
    if (!quiet && box(L"Remove " TITLE L"?", L"Your settings and saved games stay in the folder of the game.", yes_no, 2, IDNO, NULL) != IDYES) { fclose(f); return CANCELLED; }
    while (fgets(s, sizeof s, f)) {
        MultiByteToWideChar(CP_UTF8, 0, s, -1, w, ARRAYSIZE(w));
        w[ARRAYSIZE(w) - 1] = 0;
        w[wcscspn(w, L"\r\n")] = 0;
        if (!*w || wcspbrk(w, L"\\/:") || !wcscmp(w, L"installed.txt")) continue;    /* only what lies in the folder itself */
        in(p, target, w);
        DeleteFileW(p);
    }
    fclose(f);
    unlink_in(&FOLDERID_Programs);
    unlink_in(&FOLDERID_Desktop);
    RegDeleteKeyW(HKEY_CURRENT_USER, REG_KEY);
    in(p, target, L"installed.txt");
    DeleteFileW(p);
    in(p, target, L"Uninstall.exe");
    if (lstrcmpiW(p, self)) {
        int i;
        for (i = 0; i < 20 && !DeleteFileW(p) && GetLastError() != ERROR_FILE_NOT_FOUND; i++) Sleep(250);   /* it is just ending */
    }
    RemoveDirectoryW(target);                       /* only if nothing is left in it */
    if (!quiet) box(TITLE L" was removed", PathFileExistsW(target) ? target : NULL, CLOSE, 1, IDCANCEL, NULL);
    return DONE;
}

/* a program cannot remove itself: a copy in the folder for temporary files does it */
static int from_copy(void)
{
    wchar_t p[LONG_PATH], c[4 * LONG_PATH];
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    GetTempPathW(LONG_PATH - 80, p);
    wcscat(p, L"StrikeSeries64-" NAME L"-Uninstall.exe");
    if (!lstrcmpiW(p, self)) return -1;
    if (!CopyFileW(self, p, FALSE)) return -1;
    swprintf(c, ARRAYSIZE(c), L"\"%ls\" --uninstall \"%ls\"%ls", p, target, quiet ? L" --quiet" : L"");
    if (!CreateProcessW(NULL, c, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) return -1;
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return DONE;
}

#ifdef PORTABLE
/* built.txt: this program's version and the copy the game was built from */
static bool built(const wchar_t *file, bool write)
{
    wchar_t p[LONG_PATH], now[LONG_PATH + 100];
    char a[4 * LONG_PATH], b[4 * LONG_PATH];
    WIN32_FILE_ATTRIBUTE_DATA d = {0};
    size_t n;
    FILE *f;
    in(p, target, L"built.txt");
    if (*file && !GetFileAttributesExW(file, GetFileExInfoStandard, &d)) return false;
    swprintf(now, ARRAYSIZE(now), L"%ls\n%ls\n%lu", VERSION, file, d.nFileSizeLow);
    WideCharToMultiByte(CP_UTF8, 0, now, -1, a, sizeof a, NULL, NULL);
    if (!(f = _wfopen(p, write ? L"wb" : L"rb"))) return false;
    if (write) { n = fwrite(a, 1, strlen(a), f); return fclose(f) == 0 && n == strlen(a); }
    n = fread(b, 1, sizeof b - 1, f);
    b[n] = 0;
    fclose(f);
    if (*file) return !strcmp(a, b);
    return !strncmp(a, b, strlen(a) - 2);           /* any copy: only the version counts */
}

static int play(void)
{
    wchar_t exe[LONG_PATH], c[2 * LONG_PATH + 2];
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    DWORD code = 1;
    size_t i;
    for (i = 0; i < ARRAYSIZE(program); i++) {
        swprintf(exe, LONG_PATH, L"%ls\\%ls.exe", target, *first ? first : program[i]);
        if (PathFileExistsW(exe)) break;
    }
    swprintf(c, ARRAYSIZE(c), L"\"%ls\"%ls", exe, extra);
    if (!CreateProcessW(exe, c, NULL, NULL, FALSE, 0, NULL, target, &si, &pi)) return FAILED;
    AllowSetForegroundWindow(pi.dwProcessId);
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    return (int)code;
}

static int portable(void)
{
    wchar_t p[LONG_PATH];
    int r;
    if (built(source, false)) {
        if (prepare) { say(L"progress 1 Already built\n"); return DONE; }
        return play();
    }
    in(p, target, L"built.txt");
    DeleteFileW(p);
    if (!prepare) {
        if ((r = windows()) != DONE) return r;
        return built(source, true) ? play() : FAILED;
    }
    if (!*source) { say(L"wrong-input game Choose your copy of the game.\n"); return NOT_FOUND; }
    r = install();
    if (r == DONE) return built(source, true) ? DONE : FAILED;
    if (r == NOT_FOUND) say(L"wrong-input game This is not the version that is needed: " KINDS L"\n");
    else { say(*why ? why : L"The build did not finish."); say(L"\n"); }
    return r;
}
#endif

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show)
{
    int argc = 0, i, r;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc), *dir;
    bool remove = false;
    HANDLE one;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim = {.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE};
    (void)inst; (void)prev; (void)cmd; (void)show;
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    InitializeCriticalSection(&lock);
    GetModuleFileNameW(NULL, self, LONG_PATH);
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &dir))) return FAILED;
    swprintf(work, LONG_PATH, L"%ls\\StrikeSeries64\\" NAME, dir);
    swprintf(target, LONG_PATH, L"%ls\\Programs\\" TITLE L" 64bit", dir);
#ifdef PORTABLE
    shortcuts = false;
    if (!GetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", target, LONG_PATH - 20)) {
        lstrcpynW(target, self, LONG_PATH - 20);
        PathRemoveFileSpecW(target);
        wcscat(target, L"\\data");
    } else if (GetTempPathW(LONG_PATH - 20, work)) wcscat(work, L"b");      /* the launcher's own, on the game's drive */
#endif
    for (i = 1; i < argc; i++) {
        bool more = i + 1 < argc;
#ifdef PORTABLE
        if (!wcscmp(argv[i], L"--prepare")) { prepare = quiet = true; continue; }
        if (!wcscmp(argv[i], L"--data") && more) { lstrcpynW(target, argv[++i], LONG_PATH - 20); continue; }
        if (!wcscmp(argv[i], L"--game") && more) { lstrcpynW(source, argv[++i], LONG_PATH); continue; }
        if (wcslen(extra) + wcslen(argv[i]) + 4 < LONG_PATH && !wcschr(argv[i], L'"')) {
            wcscat(extra, L" \"");
            wcscat(extra, argv[i]);
            wcscat(extra, L"\"");
        }
        continue;
#endif
        if (!wcscmp(argv[i], L"--quiet")) { quiet = true; if (!remove && more) lstrcpynW(source, argv[++i], LONG_PATH); }
        else if (!wcscmp(argv[i], L"--to") && more) lstrcpynW(target, argv[++i], LONG_PATH);
        else if (!wcscmp(argv[i], L"--no-shortcuts")) shortcuts = false;
        else if (!wcscmp(argv[i], L"--uninstall") && more) { remove = true; lstrcpynW(target, argv[++i], LONG_PATH); }
        else return 2;
    }
    if (remove) return (r = from_copy()) >= 0 ? r : uninstall();
    one = CreateMutexW(NULL, TRUE, L"StrikeSeries64-" NAME L"-Setup");
    if (one && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (!quiet) box(L"The installation is running already", NULL, CLOSE, 1, IDCANCEL, (LPCWSTR)IDI_INFORMATION);
        return FAILED;
    }
    SetEnvironmentVariableW(L"PYTHONHOME", NULL);   /* another Python's settings are not for this one */
    SetEnvironmentVariableW(L"PYTHONPATH", NULL);
    SetEnvironmentVariableW(L"PYTHONSTARTUP", NULL);
    SetEnvironmentVariableW(L"PYTHONUTF8", L"1");
    SetEnvironmentVariableW(L"PYTHONNOUSERSITE", L"1");
    job = CreateJobObjectW(NULL, NULL);
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof lim);
#ifdef PORTABLE
    wcscat(target, L"\\game");
    return portable();
#endif
    if (!quiet) return windows();
    return install();
}
