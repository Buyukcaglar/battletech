// SPDX-License-Identifier: GPL-3.0-or-later
/* dialog.c - see dialog.h. The texts and buttons are Windows' own controls, so keyboard and screen readers work; only their
 * painting is done here. */
#ifndef UNICODE
#define UNICODE
#endif
#include "dialog.h"
#include <shellapi.h>
#include <wchar.h>

/* the program's own icon is a picture and is shown large; Windows' signs have their usual size */
enum { MAX_BUTTONS = 6, WIDTH = 480, EDGE = 16, SIGN = 32, PICTURE = 72, TERMS = 190, HEAD_ID = 9001, BODY_ID, FOOT_ID, LINK_ID, TERMS_HEAD_ID, TERMS_ID,
       TIMER = 1 };
typedef struct { COLORREF back, bottom, line, text, head, link, note, hover, press, face, edge, bar; bool dark; } Colours;

typedef struct {
    const Dialog *d;
    HWND win, head, body, foot, link_to, terms_head, terms, button[MAX_BUTTONS];
    HFONT normal, large, link;
    HBRUSH back, bottom;
    HICON icon;
    Colours c;
    RECT bar, frame;
    int icon_size;                  /* in pixels of the screen */
    int dpi, split, percent, answer, hover;
    bool done, open;
    wchar_t text[600];
} State;

static int px(const State *s, int v) { return MulDiv(v, s->dpi, 96); }

static void colours(State *s)
{
    static const Colours light = {RGB(255, 255, 255), RGB(243, 243, 243), RGB(223, 223, 223), RGB(0, 0, 0), RGB(0, 51, 153), RGB(0, 95, 184),
                                  RGB(80, 80, 80), RGB(229, 241, 251), RGB(204, 228, 247), RGB(253, 253, 253), RGB(173, 173, 173), RGB(0, 120, 60), false};
    static const Colours dark = {RGB(43, 43, 43), RGB(32, 32, 32), RGB(60, 60, 60), RGB(255, 255, 255), RGB(153, 235, 255), RGB(96, 205, 255),
                                 RGB(200, 200, 200), RGB(58, 58, 58), RGB(50, 50, 50), RGB(55, 55, 55), RGB(110, 110, 110), RGB(108, 203, 95), true};
    HIGHCONTRASTW hc = {.cbSize = sizeof hc};
    DWORD v = 1, n = sizeof v;
    HMODULE dwm;
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON)) {
        COLORREF w = GetSysColor(COLOR_WINDOW), t = GetSysColor(COLOR_WINDOWTEXT), l = GetSysColor(COLOR_HOTLIGHT), f = GetSysColor(COLOR_BTNFACE);
        s->c = (Colours){w, w, t, t, t, l, t, f, f, w, t, GetSysColor(COLOR_HIGHLIGHT), false};
    } else {
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
                     RRF_RT_REG_DWORD, NULL, &v, &n);
        s->c = v ? light : dark;
    }
    if (s->back) DeleteObject(s->back);
    if (s->bottom) DeleteObject(s->bottom);
    s->back = CreateSolidBrush(s->c.back);
    s->bottom = CreateSolidBrush(s->c.bottom);
    if ((dwm = LoadLibraryExW(L"dwmapi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32))) {
        typedef HRESULT (WINAPI *Set)(HWND, DWORD, const void *, DWORD);
        Set set = (Set)(void *)GetProcAddress(dwm, "DwmSetWindowAttribute");
        BOOL on = s->c.dark;
        if (set && FAILED(set(s->win, 20, &on, sizeof on))) set(s->win, 19, &on, sizeof on);    /* 19: before Windows 10 2004 */
        FreeLibrary(dwm);
    }
    if (s->terms) {                                         /* its scroll bar */
        HMODULE ux = LoadLibraryExW(L"uxtheme.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        typedef HRESULT (WINAPI *Theme)(HWND, LPCWSTR, LPCWSTR);
        Theme theme = ux ? (Theme)(void *)GetProcAddress(ux, "SetWindowTheme") : NULL;
        if (theme) theme(s->terms, s->c.dark ? L"DarkMode_Explorer" : NULL, NULL);
        if (ux) FreeLibrary(ux);
    }
}

static HFONT font(const State *s, int points, int weight)
{
    return CreateFontW(-MulDiv(points, s->dpi, 72), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
}

static int height(const State *s, HFONT f, const wchar_t *t, int w, int *used)
{
    HDC dc = GetDC(s->win);
    HGDIOBJ old = SelectObject(dc, f);
    RECT r = {0, 0, w, 0};
    DrawTextW(dc, t, -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(s->win, dc);
    if (used) *used = r.right;
    return *t ? r.bottom : 0;
}

/* the program's icon from its nearest larger size, or a sign of Windows */
static void load_icon(State *s, int size)
{
    typedef HRESULT (WINAPI *Load)(HINSTANCE, PCWSTR, int, int, HICON *);
    HMODULE cc = LoadLibraryW(L"comctl32.dll");             /* version 6, by the manifest; stays loaded */
    Load load = cc ? (Load)(void *)GetProcAddress(cc, "LoadIconWithScaleDown") : NULL;
    HINSTANCE from = s->d->icon ? NULL : GetModuleHandleW(NULL);
    LPCWSTR name = s->d->icon ? s->d->icon : MAKEINTRESOURCEW(1);
    if (s->icon && s->icon_size == size) return;
    if (s->icon) DestroyIcon(s->icon);
    s->icon = NULL;
    s->icon_size = size;
    if (!load || FAILED(load(from, name, size, size, &s->icon)))
        s->icon = from ? (HICON)LoadImageW(from, name, IMAGE_ICON, size, size, 0) : CopyIcon(LoadIconW(NULL, name));
}

/* places everything for the present dpi and gives the window its size */
static void layout(State *s, const RECT *at)
{
    const Dialog *d = s->d;
    int e = px(s, EDGE), size = px(s, d->icon ? SIGN : PICTURE), w = px(s, WIDTH), left, in, y = e, h, i, x, row = 0;
    RECT r;
    HFONT old[3] = {s->normal, s->large, s->link};
    s->normal = font(s, 9, FW_NORMAL);
    s->large = font(s, 12, FW_NORMAL);
    s->link = font(s, 11, FW_NORMAL);
    SendMessageW(s->head, WM_SETFONT, (WPARAM)s->large, TRUE);
    SendMessageW(s->body, WM_SETFONT, (WPARAM)s->normal, TRUE);
    if (s->foot) SendMessageW(s->foot, WM_SETFONT, (WPARAM)s->normal, TRUE);
    if (s->link_to) {                                       /* the picture is as high as the lines beside it */
        int all = w - 2 * e;
        size = max(size, height(s, s->large, d->head, all, NULL) + px(s, 6) + height(s, s->normal, s->text, all, NULL) + px(s, 4) +
                         height(s, s->normal, d->link, all, NULL));
    }
    load_icon(s, size);
    left = e + size + px(s, 14);
    in = w - left - e;
    h = height(s, s->large, d->head, in, NULL);
    MoveWindow(s->head, left, y, in, h, TRUE);
    y += h + px(s, s->link_to ? 6 : 10);
    h = height(s, s->normal, s->text, in, NULL);
    if (d->poll && h < px(s, 16)) h = px(s, 16);
    MoveWindow(s->body, left, y, in, h, TRUE);
    if (s->link_to) {
        int lw;
        y += h + px(s, 4);
        h = height(s, s->normal, d->link, in, &lw);
        MoveWindow(s->link_to, left, y, min(lw + 2, in), h, TRUE);
    }
    y += h + px(s, 14);
    if (s->terms) {
        if (y < e + size + px(s, 14)) y = e + size + px(s, 14);
        SendMessageW(s->terms_head, WM_SETFONT, (WPARAM)s->normal, TRUE);
        SendMessageW(s->terms, WM_SETFONT, (WPARAM)s->normal, TRUE);
        h = height(s, s->normal, d->terms_head, w - 2 * e, NULL);
        MoveWindow(s->terms_head, e, y, w - 2 * e, h, TRUE);
        y += h + px(s, 5);
        SetRect(&s->frame, e, y, w - e, y + px(s, TERMS));
        MoveWindow(s->terms, e + 1, y + 1, w - 2 * e - 2, px(s, TERMS) - 2, TRUE);
        SendMessageW(s->terms, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(px(s, 6), px(s, 6)));
        y += px(s, TERMS) + px(s, 10);
    }
    if (d->poll) {
        SetRect(&s->bar, left, y, w - e, y + px(s, 6));
        y += px(s, 6) + px(s, 18);
    }
    for (i = 0; i < d->buttons; i++) if (d->button[i].note) {
        h = px(s, 20) + height(s, s->link, d->button[i].text, in - px(s, 52), NULL) + height(s, s->normal, d->button[i].note, in - px(s, 52), NULL);
        MoveWindow(s->button[i], left, y, in, h, TRUE);
        y += h + px(s, 6);
    } else row = 1;
    if (y < size + 2 * e) y = size + 2 * e;
    y += px(s, 4);
    s->split = y;
    if (row || d->foot) {
        int bh = px(s, 28);
        y += px(s, 12);
        for (x = w - e, i = d->buttons - 1; i >= 0; i--) if (!d->button[i].note) {
            int bw;
            height(s, s->normal, d->button[i].text, w, &bw);
            bw = max(bw + px(s, 28), px(s, 88));
            x -= bw;
            MoveWindow(s->button[i], x, y, bw, bh, TRUE);
            x -= px(s, 8);
        }
        if (s->foot) {
            h = height(s, s->normal, d->foot, x - e, NULL);
            if (h > bh) { MoveWindow(s->foot, e, y, x - e, h, TRUE); bh = h; }
            else MoveWindow(s->foot, e, y + (bh - h) / 2, x - e, h, TRUE);
        }
        y += bh + px(s, 12);
    }
    SetRect(&r, 0, 0, w, y);
    {
        typedef BOOL (WINAPI *Adjust)(LPRECT, DWORD, BOOL, DWORD, UINT);
        Adjust adjust = (Adjust)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi");
        DWORD style = (DWORD)GetWindowLongPtrW(s->win, GWL_STYLE), ex = (DWORD)GetWindowLongPtrW(s->win, GWL_EXSTYLE);
        if (adjust) adjust(&r, style, FALSE, ex, (UINT)s->dpi);
        else AdjustWindowRectEx(&r, style, FALSE, ex);
    }
    w = r.right - r.left;
    h = r.bottom - r.top;
    if (at) SetWindowPos(s->win, NULL, at->left, at->top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    else {
        MONITORINFO m = {.cbSize = sizeof m};
        RECT o;
        GetMonitorInfoW(MonitorFromWindow(d->owner ? d->owner : s->win, MONITOR_DEFAULTTOPRIMARY), &m);
        if (!d->owner || !GetWindowRect(d->owner, &o)) o = m.rcWork;
        SetWindowPos(s->win, NULL, (o.left + o.right - w) / 2, (o.top + o.bottom - h) / 2, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    for (i = 0; i < 3; i++) if (old[i]) DeleteObject(old[i]);
    InvalidateRect(s->win, NULL, TRUE);
}

static void fill(HDC dc, const RECT *r, COLORREF c)
{
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, r, b);
    DeleteObject(b);
}

static void draw_link(State *s, const DRAWITEMSTRUCT *i)
{
    LOGFONTW f;
    HFONT line;
    HGDIOBJ old;
    RECT r = i->rcItem;
    GetObjectW(s->normal, sizeof f, &f);
    f.lfUnderline = TRUE;
    line = CreateFontIndirectW(&f);
    fill(i->hDC, &r, s->c.back);
    old = SelectObject(i->hDC, line);
    SetBkMode(i->hDC, TRANSPARENT);
    SetTextColor(i->hDC, s->c.link);
    DrawTextW(i->hDC, s->d->link, -1, &r, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(i->hDC, old);
    DeleteObject(line);
    if ((i->itemState & ODS_FOCUS) && !(i->itemState & ODS_NOFOCUSRECT)) DrawFocusRect(i->hDC, &r);
}

static void draw_button(State *s, const DRAWITEMSTRUCT *i)
{
    int k = (int)i->CtlID - 1;
    const DialogButton *b = &s->d->button[k];
    bool hot = s->hover == k, down = i->itemState & ODS_SELECTED, focus = i->itemState & ODS_FOCUS, off = i->itemState & ODS_DISABLED;
    RECT r = i->rcItem;
    COLORREF under = b->note ? s->c.back : s->c.bottom, face = down ? s->c.press : hot ? s->c.hover : b->note ? s->c.back : s->c.face;
    HPEN pen = CreatePen(PS_SOLID, 1, focus ? s->c.link : b->note ? (hot ? s->c.edge : face) : s->c.edge);
    HBRUSH brush = CreateSolidBrush(face);
    HGDIOBJ op, ob, of;
    fill(i->hDC, &r, under);
    op = SelectObject(i->hDC, pen);
    ob = SelectObject(i->hDC, brush);
    RoundRect(i->hDC, r.left, r.top, r.right, r.bottom, px(s, 8), px(s, 8));
    SetBkMode(i->hDC, TRANSPARENT);
    if (b->note) {
        int x = r.left + px(s, 14), y, a = px(s, 5), hh;
        RECT t = {r.left + px(s, 42), r.top + px(s, 9), r.right - px(s, 10), r.bottom};
        HPEN arrow = CreatePen(PS_SOLID, max(1, px(s, 3) / 2), s->c.link);
        of = SelectObject(i->hDC, s->link);
        SetTextColor(i->hDC, s->c.link);
        hh = DrawTextW(i->hDC, b->text, -1, &t, DT_WORDBREAK | DT_NOPREFIX);
        y = t.top + px(s, 11);
        SelectObject(i->hDC, arrow);
        MoveToEx(i->hDC, x, y, NULL); LineTo(i->hDC, x + px(s, 16), y);
        MoveToEx(i->hDC, x + px(s, 16) - a, y - a, NULL); LineTo(i->hDC, x + px(s, 16), y); LineTo(i->hDC, x + px(s, 16) - a - 1, y + a + 1);
        SelectObject(i->hDC, op);
        DeleteObject(arrow);
        t.top += hh;
        SelectObject(i->hDC, s->normal);
        SetTextColor(i->hDC, s->c.note);
        DrawTextW(i->hDC, b->note, -1, &t, DT_WORDBREAK | DT_NOPREFIX);
    } else {
        of = SelectObject(i->hDC, s->normal);
        SetTextColor(i->hDC, off ? s->c.edge : s->c.text);
        DrawTextW(i->hDC, b->text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    SelectObject(i->hDC, of);
    SelectObject(i->hDC, ob);
    SelectObject(i->hDC, op);
    DeleteObject(pen);
    DeleteObject(brush);
}

/* what the mouse is over; the rest is the normal button */
static LRESULT CALLBACK button_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    State *s = (State *)GetWindowLongPtrW(GetParent(h), GWLP_USERDATA);
    WNDPROC was = (WNDPROC)GetWindowLongPtrW(h, GWLP_USERDATA);
    int k = GetDlgCtrlID(h) - 1;
    if (s && m == WM_MOUSEMOVE && s->hover != k) {
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        s->hover = k;
        InvalidateRect(h, NULL, FALSE);
    }
    if (s && m == WM_MOUSELEAVE) { if (s->hover == k) s->hover = -1; InvalidateRect(h, NULL, FALSE); }
    return CallWindowProcW(was, h, m, w, l);
}

static void answer(State *s, int id)
{
    const Dialog *d = s->d;
    if (s->open || s->done) return;                 /* a question about it is open */
    if (d->leave) {
        bool go;
        s->open = true;
        go = d->leave(s->win);
        s->open = false;
        if (!go) return;
    }
    s->answer = id;
    s->done = true;
}

static LRESULT CALLBACK window_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    State *s = (State *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW *)l)->lpCreateParams);
    if (!s) return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT p;
        RECT r, b;
        BeginPaint(h, &p);
        GetClientRect(h, &r);
        b = r;
        r.bottom = s->split;
        b.top = s->split;
        fill(p.hdc, &r, s->c.back);
        if (b.top < b.bottom) {
            fill(p.hdc, &b, s->c.bottom);
            b.bottom = b.top + 1;
            fill(p.hdc, &b, s->c.line);
        }
        if (s->icon) DrawIconEx(p.hdc, px(s, EDGE), px(s, EDGE), s->icon, s->icon_size, s->icon_size, 0, NULL, DI_NORMAL);
        if (s->d->poll) {
            r = s->bar;
            fill(p.hdc, &r, s->c.line);
            r.right = r.left + MulDiv(r.right - r.left, s->percent, 100);
            fill(p.hdc, &r, s->c.bar);
        }
        if (s->terms) {
            HBRUSH edge = CreateSolidBrush(s->c.edge);
            FrameRect(p.hdc, &s->frame, edge);
            DeleteObject(edge);
        }
        EndPaint(h, &p);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
        SetTextColor((HDC)w, (HWND)l == s->head ? s->c.head : (HWND)l == s->foot ? s->c.note : s->c.text);
        SetBkColor((HDC)w, (HWND)l == s->foot ? s->c.bottom : s->c.back);
        return (LRESULT)((HWND)l == s->foot ? s->bottom : s->back);
    case WM_CTLCOLORBTN: return (LRESULT)s->back;
    case WM_DRAWITEM:
        if (w == LINK_ID) draw_link(s, (const DRAWITEMSTRUCT *)l);
        else draw_button(s, (const DRAWITEMSTRUCT *)l);
        return TRUE;
    case WM_SETCURSOR:
        if (!s->link_to || (HWND)w != s->link_to) break;
        SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_HAND));
        return TRUE;
    case WM_COMMAND:
        if (HIWORD(w) != BN_CLICKED) return 0;
        if (l && LOWORD(w) == LINK_ID) ShellExecuteW(h, L"open", s->d->link, NULL, NULL, SW_SHOWNORMAL);
        else if (l && LOWORD(w) >= 1 && LOWORD(w) <= s->d->buttons) answer(s, s->d->button[LOWORD(w) - 1].id);
        else if (!l && LOWORD(w) == IDCANCEL) answer(s, s->d->cancel);          /* Esc */
        return 0;
    case WM_CLOSE: answer(s, s->d->cancel); return 0;
    case WM_TIMER:
        if (!s->d->poll || s->done) return 0;
        {
            int was = s->percent;
            wchar_t t[600];
            lstrcpynW(t, s->text, 600);
            if (s->d->poll(&s->percent, t, 600)) { if (!s->open) { s->answer = 0; s->done = true; } return 0; }
            if (wcscmp(t, s->text)) { lstrcpynW(s->text, t, 600); SetWindowTextW(s->body, t); }
            if (was != s->percent) InvalidateRect(h, &s->bar, FALSE);
        }
        return 0;
    case WM_SETTINGCHANGE: case WM_THEMECHANGED: case WM_SYSCOLORCHANGE:       /* the theme was switched meanwhile */
        colours(s);
        RedrawWindow(h, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
        return 0;
    case WM_DPICHANGED:
        s->dpi = HIWORD(w);
        layout(s, (const RECT *)l);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int dialog(const Dialog *d)
{
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW c = {.lpfnWndProc = window_proc, .hInstance = inst, .hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW),
                   .hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1)), .lpszClassName = L"StrikeDialog"};
    State s = {.d = d, .answer = d->cancel, .hover = -1};
    HDC dc = GetDC(NULL);
    MSG m;
    int i;
    RegisterClassW(&c);
    s.dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(NULL, dc);
    lstrcpynW(s.text, d->body ? d->body : L"", 600);
    s.win = CreateWindowExW(d->owner ? WS_EX_DLGMODALFRAME : 0, c.lpszClassName, d->title,
                            WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN | (d->poll ? WS_MINIMIZEBOX : 0), 0, 0, 100, 100, d->owner, NULL, inst, &s);
    if (!s.win) return d->cancel;
    {
        typedef UINT (WINAPI *Dpi)(HWND);
        Dpi dpi = (Dpi)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
        if (dpi) s.dpi = (int)dpi(s.win);
    }
    s.head = CreateWindowW(L"STATIC", d->head, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 0, 0, 1, 1, s.win, (HMENU)(INT_PTR)HEAD_ID, inst, NULL);
    s.body = CreateWindowW(L"STATIC", s.text, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 0, 0, 1, 1, s.win, (HMENU)(INT_PTR)BODY_ID, inst, NULL);
    if (d->foot) s.foot = CreateWindowW(L"STATIC", d->foot, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 0, 0, 1, 1, s.win, (HMENU)(INT_PTR)FOOT_ID, inst, NULL);
    for (i = 0; i < d->buttons && i < MAX_BUTTONS; i++) {
        s.button[i] = CreateWindowW(L"BUTTON", d->button[i].text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 1, 1, s.win,
                                    (HMENU)(INT_PTR)(i + 1), inst, NULL);
        SetWindowLongPtrW(s.button[i], GWLP_USERDATA, GetWindowLongPtrW(s.button[i], GWLP_WNDPROC));
        SetWindowLongPtrW(s.button[i], GWLP_WNDPROC, (LONG_PTR)button_proc);
    }
    if (d->link) s.link_to = CreateWindowW(L"BUTTON", d->link, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 1, 1, s.win,
                                           (HMENU)(INT_PTR)LINK_ID, inst, NULL);
    if (d->terms) {
        s.terms_head = CreateWindowW(L"STATIC", d->terms_head, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 0, 0, 1, 1, s.win, (HMENU)(INT_PTR)TERMS_HEAD_ID,
                                     inst, NULL);
        s.terms = CreateWindowW(L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                                0, 0, 1, 1, s.win, (HMENU)(INT_PTR)TERMS_ID, inst, NULL);
    }
    colours(&s);
    layout(&s, NULL);
    if (s.terms) SetWindowTextW(s.terms, d->terms);         /* it breaks the lines for the size that it has now */
    if (d->owner) EnableWindow(d->owner, FALSE);
    if (d->poll) SetTimer(s.win, TIMER, 100, NULL);
    ShowWindow(s.win, SW_SHOW);
    SetForegroundWindow(s.win);
    if (d->buttons) SetFocus(s.button[0]);
    while (!s.done && GetMessageW(&m, NULL, 0, 0) > 0) {
        if (m.message == WM_KEYDOWN && m.wParam == VK_RETURN && GetParent(m.hwnd) == s.win) {
            SendMessageW(m.hwnd == s.terms ? s.button[0] : m.hwnd, BM_CLICK, 0, 0);
            continue;
        }
        if (!IsDialogMessageW(s.win, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
    if (d->owner) { EnableWindow(d->owner, TRUE); SetForegroundWindow(d->owner); }     /* before it goes, or another program gets the focus */
    DestroyWindow(s.win);
    if (s.icon) DestroyIcon(s.icon);
    DeleteObject(s.normal); DeleteObject(s.large); DeleteObject(s.link); DeleteObject(s.back); DeleteObject(s.bottom);
    return s.answer;
}
