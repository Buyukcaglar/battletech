// SPDX-License-Identifier: GPL-3.0-or-later
/* installer.c - "NAME-Setup.exe" for players: asks for the player's own game file, then builds the game from it on this
 * computer and installs it for this user, without administrator rights. It contains this repository's files and the portable
 * Python (made by tools/make_installer.py), nothing of the game. The work itself is done by tools/setup.py.
 *
 * Usage: Setup.exe                                                      with windows
 *        Setup.exe --quiet FILE [--to DIR] [--no-shortcuts]             without; the exit code tells: 0 good
 *        Setup.exe --uninstall DIR [--quiet]                            what Windows' list of apps calls */
#define COBJMACROS
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <stdbool.h>
#include <stdio.h>
#include <wchar.h>
#include "installer_config.h"                       /* TITLE, NAME, KINDS, FILTER, VERSION */

enum { LONG_PATH = 1024, DONE = 0, FAILED = 1, NOT_FOUND = 3, CANCELLED = 4 };
#define REG_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\StrikeSeries64-" NAME

static wchar_t work[LONG_PATH], target[LONG_PATH], source[LONG_PATH], self[LONG_PATH];
static bool quiet, shortcuts = true;

/* what the working thread tells the window */
static CRITICAL_SECTION lock;
static int percent, result;
static wchar_t text[300], why[1200], first[64];
static volatile LONG ended, cancel;
static HANDLE job;

static void status(int p, const wchar_t *t)
{
    EnterCriticalSection(&lock);
    if (p >= 0) percent = p;
    if (t) lstrcpynW(text, t, ARRAYSIZE(text));
    LeaveCriticalSection(&lock);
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
    if (lstrcmpiW(p, self)) CopyFileW(self, p, FALSE);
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
static int box(const wchar_t *head, const wchar_t *body, const TASKDIALOG_BUTTON *b, int n, PCWSTR icon, int standard)
{
    int r = IDCANCEL;
    TASKDIALOGCONFIG t = {.cbSize = sizeof t, .dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | (n ? TDF_USE_COMMAND_LINKS : 0), .dwCommonButtons = standard,
                          .pszWindowTitle = TITLE L" 64bit", .pszMainIcon = icon, .pszMainInstruction = head, .pszContent = body,
                          .cButtons = (UINT)n, .pButtons = b};
    if (!icon && FindResourceW(NULL, MAKEINTRESOURCEW(1), RT_GROUP_ICON)) {      /* the game's */
        t.hInstance = GetModuleHandleW(NULL);
        t.pszMainIcon = MAKEINTRESOURCEW(1);
    }
    TaskDialogIndirect(&t, &r, NULL, NULL);
    return r;
}

static HRESULT CALLBACK busy(HWND h, UINT msg, WPARAM w, LPARAM l, LONG_PTR ref)
{
    static wchar_t shown[300];
    (void)l; (void)ref;
    if (msg == TDN_CREATED) { shown[0] = 0; SendMessageW(h, TDM_SET_PROGRESS_BAR_RANGE, 0, MAKELPARAM(0, 100)); }
    if (msg == TDN_TIMER) {
        if (ended) { SendMessageW(h, TDM_CLICK_BUTTON, IDCANCEL, 0); return S_OK; }
        EnterCriticalSection(&lock);
        SendMessageW(h, TDM_SET_PROGRESS_BAR_POS, (WPARAM)percent, 0);
        if (wcscmp(shown, text)) { lstrcpynW(shown, text, ARRAYSIZE(shown)); SendMessageW(h, TDM_SET_ELEMENT_TEXT, TDE_CONTENT, (LPARAM)shown); }
        LeaveCriticalSection(&lock);
    }
    if (msg == TDN_BUTTON_CLICKED && w == IDCANCEL && !ended) {
        if (MessageBoxW(h, L"Stop the installation?", TITLE L" 64bit", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES && !ended) {
            InterlockedExchange(&cancel, 1);
            TerminateJobObject(job, 1);
            SendMessageW(h, TDM_ENABLE_BUTTON, IDCANCEL, 0);
        }
        return S_FALSE;                             /* it closes when the work has ended */
    }
    return S_OK;
}

static void work_window(void)
{
    TASKDIALOGCONFIG t = {.cbSize = sizeof t, .dwFlags = TDF_SHOW_PROGRESS_BAR | TDF_CALLBACK_TIMER | TDF_ALLOW_DIALOG_CANCELLATION | TDF_CAN_BE_MINIMIZED,
                          .dwCommonButtons = TDCBF_CANCEL_BUTTON, .pszWindowTitle = TITLE L" 64bit", .pszMainInstruction = L"Installing " TITLE,
                          .pszContent = L"Preparing", .pfCallback = busy, .cxWidth = 260,
                          .pszFooter = L"This takes some minutes. You can go on using the computer."};
    HANDLE th;
    ended = cancel = 0;
    th = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    TaskDialogIndirect(&t, NULL, NULL, NULL);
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
    static const TASKDIALOG_BUTTON ask[] = {
        {PICK, L"Choose my game file\nIf you know where it is"}, {FOLDER, L"Search a folder for it\nFor example your Downloads folder"}};
    static const TASKDIALOG_BUTTON good[] = {{PLAY, L"Play now"}, {IDCANCEL, L"Close"}};
    static const TASKDIALOG_BUTTON bad[] = {{AGAIN, L"Try again\nWhat was downloaded is kept"}, {LOG, L"Show the details"}};
    const wchar_t *head = L"Install " TITLE;
    const wchar_t *body = L"You need your own copy of the game: " KINDS L"\n\nThe game is then built from it on this computer. About "
                          L"210 MB are downloaded for that, and removed afterwards.";
    wchar_t t[2000];
    int b;
    for (;;) {
        b = box(head, body, ask, 2, NULL, TDCBF_CANCEL_BUTTON);
        if (b != PICK && b != FOLDER) return CANCELLED;
        if (!choose(b == FOLDER)) continue;
        for (;;) {
            work_window();
            if (result != FAILED) break;
            swprintf(t, ARRAYSIZE(t), L"%ls", *why ? why : L"Something went wrong.");
            b = box(L"The installation did not finish", t, bad, 2, TD_ERROR_ICON, TDCBF_CLOSE_BUTTON);
            if (b == LOG) { in(t, work, L"setup.log"); ShellExecuteW(NULL, L"open", L"notepad.exe", t, NULL, SW_SHOWNORMAL); return FAILED; }
            if (b != AGAIN) return FAILED;
        }
        if (result == CANCELLED) { remove_tree(work); return CANCELLED; }
        if (result == DONE) break;
        head = L"That is not the game file";
        body = L"This file or folder does not hold the version that is needed: " KINDS L"\n\nOther versions of the game do not work.";
    }
    if (box(TITLE L" is ready", L"You find it on the desktop and in the Start menu. In the game, F1 shows the settings and keys."
            L"\n\nIf you play from a CD image, leave that file where it is.", good, 2, NULL, 0) == PLAY) {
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
    wchar_t p[LONG_PATH], w[300];
    char s[600];
    FILE *f;
    in(p, target, L"installed.txt");
    if (!(f = _wfopen(p, L"rb"))) {
        if (!quiet) box(TITLE L" was not found", target, NULL, 0, TD_WARNING_ICON, TDCBF_CLOSE_BUTTON);
        return FAILED;
    }
    if (!quiet && box(L"Remove " TITLE L"?", L"Your settings and saved games stay in the folder of the game.", NULL, 0, TD_WARNING_ICON,
                      TDCBF_YES_BUTTON | TDCBF_NO_BUTTON) != IDYES) { fclose(f); return CANCELLED; }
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
    if (!quiet) box(TITLE L" was removed", PathFileExistsW(target) ? target : NULL, NULL, 0, TD_INFORMATION_ICON, TDCBF_CLOSE_BUTTON);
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
    for (i = 1; i < argc; i++) {
        bool more = i + 1 < argc;
        if (!wcscmp(argv[i], L"--quiet")) { quiet = true; if (!remove && more) lstrcpynW(source, argv[++i], LONG_PATH); }
        else if (!wcscmp(argv[i], L"--to") && more) lstrcpynW(target, argv[++i], LONG_PATH);
        else if (!wcscmp(argv[i], L"--no-shortcuts")) shortcuts = false;
        else if (!wcscmp(argv[i], L"--uninstall") && more) { remove = true; lstrcpynW(target, argv[++i], LONG_PATH); }
        else return 2;
    }
    if (remove) return (r = from_copy()) >= 0 ? r : uninstall();
    one = CreateMutexW(NULL, TRUE, L"StrikeSeries64-" NAME L"-Setup");
    if (one && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (!quiet) box(L"The installation is running already", NULL, NULL, 0, TD_INFORMATION_ICON, TDCBF_CLOSE_BUTTON);
        return FAILED;
    }
    SetEnvironmentVariableW(L"PYTHONHOME", NULL);   /* another Python's settings are not for this one */
    SetEnvironmentVariableW(L"PYTHONPATH", NULL);
    SetEnvironmentVariableW(L"PYTHONSTARTUP", NULL);
    SetEnvironmentVariableW(L"PYTHONUTF8", L"1");
    SetEnvironmentVariableW(L"PYTHONNOUSERSITE", L"1");
    job = CreateJobObjectW(NULL, NULL);
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof lim);
    if (!quiet) return windows();
    return install();
}
