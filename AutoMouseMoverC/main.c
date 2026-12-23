/*
 * Automatic Mouse Mover - native Win32 port of the C# / WinForms application
 * by Emanuele Bellocchia. MIT license, see LICENSE.
 *
 * The "Start minimized" option is an addition; the rest follows the original.
 *
 * Positions are those the original has on screen at run time (controls below
 * the added check box are moved down 25 pixels). It is not
 * DPI-aware, and neither is this program, so they are plain 96 DPI pixels.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <strsafe.h>
#include <limits.h>
#include "mover.h"

#define APP_NAME     L"Automatic Mouse Mover"
#define TIMER_CURSOR 1
#define TRAY_ID      1
#define WM_TRAY      (WM_APP + 1)

#define PERIOD_MIN   2
#define PERIOD_MAX   30
#define PIXEL_MIN    1
#define PIXEL_MAX    200

/* Defaults for missing settings, and for when a saved number is out of range */
#define DEF_PERIOD   5
#define DEF_PIXEL    5

enum {
    IDC_START = 100, IDC_PIXEL, IDC_PIXEL_SPIN, IDC_PERIOD, IDC_PERIOD_SPIN,
    IDC_STOP, IDC_MINIMIZE, IDC_SHOWICON, IDC_STARTMIN, IDC_LEFTCLICK, IDC_CLOSE,
    IDM_ABOUT = 200, IDM_ENGLISH, IDM_ITALIAN, IDM_OPEN, IDM_CLOSE
};

typedef struct {
    int clientW, clientH;
    int boxX, secondsX, stopX, buttonY[2], statusY;   /* buttonY: Start, Stop */
    int leftClickW, minimizeW, showIconW, startMinW;
    const WCHAR *start, *stop, *time, *pixel, *seconds;
    const WCHAR *leftClick, *minimize, *showIcon, *startMin;
    const WCHAR *status, *idle, *running;
    const WCHAR *language, *english, *italian, *about;
    const WCHAR *open, *close, *balloon;
    const WCHAR *version, *rights;
} LANGUAGE;

static const LANGUAGE LANG_EN = {
    346, 269, 214, 279, 239, { 206, 206 }, 247, 185, 203, 215, 120,
    L"Start", L"Stop", L"Move when PC is idle for:", L"Number of pixel to move mouse:", L"seconds",
    L"Left-click after moving mouse", L"Minimize to tray bar when started", L"Show tray bar icon when minimized", L"Start minimized",
    L"Status:", L"idle", L"running",
    L"Language", L"English", L"Italian", L"About",
    L"Open", L"Close", L"Automatic Mouse Mover is running in background",
    L"Version 1.2.0.0", L"All rights reserved."
};

static const LANGUAGE LANG_IT = {
    375, 264, 242, 305, 269, { 206, 198 }, 242, 238, 197, 185, 130,
    L"Avvia", L"Ferma", L"Muovi quando il PC è in idle per:", L"Numero di pixel per muovere il mouse:", L"secondi",
    L"Click sinistro dopo aver mosso il cursore", L"Minimizza nella tray bar all'avvio", L"Visualizza l'icona nella tray bar", L"Avvia minimizzato",
    L"Stato:", L"pronto", L"in esecuzione",
    L"Lingua", L"Inglese", L"Italiano", L"Info",
    L"Apri", L"Chiudi", L"Automatic Mouse Mover è in esecuzione in background",
    L"Versione 1.2.0.0", L"Tutti i diritti riservati."
};

/* A number box: a borderless edit and a spinner; the main window paints the frame */
typedef struct { int id, spinId, y, min, max, value; HWND edit, spin; } NUMBOX;

static HINSTANCE       g_inst;
static const LANGUAGE *g_lang;
static HWND            g_main, g_owner, g_strip, g_status;
static HWND            g_start, g_stop, g_minimize, g_showIcon, g_startMin, g_leftClick;
static HFONT           g_font, g_stripFont;
static NUMBOX          g_pixel  = { IDC_PIXEL,  IDC_PIXEL_SPIN,  73, PIXEL_MIN,  PIXEL_MAX,  DEF_PIXEL };
static NUMBOX          g_period = { IDC_PERIOD, IDC_PERIOD_SPIN, 43, PERIOD_MIN, PERIOD_MAX, DEF_PERIOD };
static BOOL            g_running, g_guiEnabled = TRUE, g_trayVisible;
static UINT            g_taskbarCreated;
static WCHAR           g_ini[MAX_PATH];

/* ------------------------------------------------------------------ helpers */

static HWND AddControl(HWND parent, const WCHAR *cls, const WCHAR *text, DWORD style,
                       int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | style,
                             x, y, w, h, parent, (HMENU)(INT_PTR)id, g_inst, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, FALSE);
    return c;
}

/* WinForms labels draw their text 3 pixels in from the label's left edge */
static void AddLabel(HWND parent, const WCHAR *text, int x, int y)
{
    SIZE size;
    HDC  dc = GetDC(parent);
    SelectObject(dc, g_font);
    GetTextExtentPoint32W(dc, text, lstrlenW(text), &size);
    ReleaseDC(parent, dc);
    AddControl(parent, L"STATIC", text, SS_LEFTNOWORDWRAP | SS_NOPREFIX, x + 3, y, size.cx + 1, 15, -1);
}

static BOOL IsChecked(HWND box) { return Button_GetCheck(box) == BST_CHECKED; }
static void SetChecked(HWND box, BOOL on) { Button_SetCheck(box, on ? BST_CHECKED : BST_UNCHECKED); }

/* The focused button is the default one, as in WinForms */
static void MarkDefaultButton(HWND button, UINT code)
{
    if (code == BN_SETFOCUS)
        SendMessageW(button, BM_SETSTYLE, BS_DEFPUSHBUTTON, TRUE);
    else if (code == BN_KILLFOCUS)
        SendMessageW(button, BM_SETSTYLE, BS_PUSHBUTTON, TRUE);
}

/* Themed check boxes, with the glyph and text where WinForms puts them */
static LRESULT DrawCheckBox(const NMCUSTOMDRAW *cd)
{
    HWND   box = cd->hdr.hwndFrom;
    HTHEME theme;
    RECT   rc = cd->rc, glyph;
    SIZE   size;
    WCHAR  text[64];
    BOOL   on = IsWindowEnabled(box);
    int    state;

    if (cd->dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
    theme = OpenThemeData(box, L"Button");
    if (!theme) return CDRF_DODEFAULT;
    state = !on ? CBS_UNCHECKEDDISABLED
          : (Button_GetState(box) & BST_PUSHED) ? CBS_UNCHECKEDPRESSED
          : (Button_GetState(box) & BST_HOT) ? CBS_UNCHECKEDHOT : CBS_UNCHECKEDNORMAL;
    if (IsChecked(box)) state += CBS_CHECKEDNORMAL - CBS_UNCHECKEDNORMAL;
    GetThemePartSize(theme, cd->hdc, BP_CHECKBOX, state, NULL, TS_DRAW, &size);
    FillRect(cd->hdc, &rc, GetSysColorBrush(COLOR_BTNFACE));
    SetRect(&glyph, rc.left, rc.top + (rc.bottom - rc.top - size.cy) / 2 - 1, 0, 0);
    glyph.right = glyph.left + size.cx;
    glyph.bottom = glyph.top + size.cy;
    DrawThemeBackground(theme, cd->hdc, BP_CHECKBOX, state, &glyph, NULL);
    CloseThemeData(theme);

    GetWindowTextW(box, text, ARRAYSIZE(text));
    SelectObject(cd->hdc, g_font);
    SetBkMode(cd->hdc, TRANSPARENT);
    SetTextColor(cd->hdc, GetSysColor(on ? COLOR_BTNTEXT : COLOR_BTNSHADOW));
    rc.left += 19;
    rc.top += 1;
    DrawTextW(cd->hdc, text, -1, &rc, DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP);
    if (GetFocus() == box && !(SendMessageW(box, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        DrawTextW(cd->hdc, text, -1, &rc, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
        rc.left -= 1; rc.right += 1;
        DrawFocusRect(cd->hdc, &rc);
    }
    return CDRF_SKIPDEFAULT;
}

static void SetWindowIcons(HWND w)
{
    SendMessageW(w, WM_SETICON, ICON_BIG, (LPARAM)LoadImageW(g_inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                 GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED));
    SendMessageW(w, WM_SETICON, ICON_SMALL, (LPARAM)LoadImageW(g_inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                 GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
}

/* --------------------------------------------------------------- number box */

static void NumSet(NUMBOX *n, int value)
{
    n->value = value;
    if (n->edit) SetDlgItemInt(g_main, n->id, (UINT)value, FALSE);
}

/* Take what was typed: clamp it, or go back to the last value if it is not a number */
static int NumGet(NUMBOX *n)
{
    WCHAR text[16];
    int   v = 0, i;

    GetWindowTextW(n->edit, text, ARRAYSIZE(text));
    for (i = 0; text[i] >= L'0' && text[i] <= L'9'; i++)
        if (v <= n->max) v = v * 10 + (text[i] - L'0');
    if (i == 0 || text[i])  v = n->value;
    if (v < n->min) v = n->min;
    if (v > n->max) v = n->max;
    NumSet(n, v);
    return v;
}

static LRESULT CALLBACK NumEditProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref)
{
    NUMBOX *n = (NUMBOX *)ref;
    static int wheel;

    if (msg == WM_MOUSEWHEEL) {
        UINT lines = 3;
        int  steps, v;
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
        if (lines == 0 || (GET_KEYSTATE_WPARAM(wp) & (MK_SHIFT | MK_LBUTTON | MK_RBUTTON | MK_MBUTTON))) return 0;
        if (lines == WHEEL_PAGESCROLL || lines > 100) lines = 3;
        wheel += GET_WHEEL_DELTA_WPARAM(wp) * (int)lines;
        steps = wheel / WHEEL_DELTA;
        wheel -= steps * WHEEL_DELTA;
        v = NumGet(n) + steps;
        NumSet(n, v < n->min ? n->min : v > n->max ? n->max : v);
        return 0;
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(h, NumEditProc, id);
    return DefSubclassProc(h, msg, wp, lp);
}

static void NumCreate(NUMBOX *n)
{
    UDACCEL accel = { 0, 1 };
    int     x = g_lang->boxX;

    n->edit = AddControl(g_main, L"EDIT", L"", WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL, x + 2, n->y + 2, 39, 19, n->id);
    SendMessageW(n->edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    n->spin = AddControl(g_main, UPDOWN_CLASSW, L"", UDS_SETBUDDYINT | UDS_ARROWKEYS | UDS_NOTHOUSANDS,
                         x + 42, n->y + 1, 16, 21, n->spinId);
    SendMessageW(n->spin, UDM_SETBUDDY, (WPARAM)n->edit, 0);
    /* After the spinner has hooked the edit, or it would take the mouse wheel first */
    SetWindowSubclass(n->edit, NumEditProc, 1, (DWORD_PTR)n);
    MoveWindow(n->spin, x + 42, n->y + 1, 16, 21, FALSE);   /* setting the buddy resizes it */
    SendMessageW(n->spin, UDM_SETRANGE32, n->min, n->max);
    SendMessageW(n->spin, UDM_SETACCEL, 1, (LPARAM)&accel);
    NumSet(n, n->value);
}

static void NumEnable(NUMBOX *n, BOOL on)
{
    RECT rc = { g_lang->boxX, n->y, g_lang->boxX + 59, n->y + 23 };
    EnableWindow(n->edit, on);
    EnableWindow(n->spin, on);
    InvalidateRect(g_main, &rc, TRUE);
}

static void NumPaintFrame(HDC dc, const NUMBOX *n)
{
    RECT   rc = { g_lang->boxX, n->y, g_lang->boxX + 59, n->y + 23 };
    HBRUSH frame = CreateSolidBrush(RGB(0xAB, 0xAD, 0xB3));

    FillRect(dc, &rc, frame);
    DeleteObject(frame);
    InflateRect(&rc, -1, -1);
    FillRect(dc, &rc, GetSysColorBrush(COLOR_BTNFACE));
    if (IsWindowEnabled(n->edit)) {
        rc.right = g_lang->boxX + 42;
        FillRect(dc, &rc, GetSysColorBrush(COLOR_WINDOW));
    }
}

/* ----------------------------------------------------- menu and status strips */

static int  s_hot = -1;       /* highlighted menu item */
static BOOL s_keyMode;        /* menu reached with Alt or F10 */
static HWND s_prevFocus;

static void StripItemRect(HWND strip, int item, RECT *rc)
{
    HDC   dc = GetDC(strip);
    SIZE  lang, about;

    SelectObject(dc, g_font);
    GetTextExtentPoint32W(dc, g_lang->language, lstrlenW(g_lang->language), &lang);
    GetTextExtentPoint32W(dc, g_lang->about, lstrlenW(g_lang->about), &about);
    ReleaseDC(strip, dc);
    SetRect(rc, 7, 2, 7 + lang.cx + 19, 22);
    if (item == 1) SetRect(rc, rc->right, 2, rc->right + about.cx + 19, 22);
}

static int StripHit(HWND strip, POINT pt)
{
    RECT rc;
    int  i;
    for (i = 0; i < 2; i++) {
        StripItemRect(strip, i, &rc);
        if (PtInRect(&rc, pt)) return i;
    }
    return -1;
}

static void StripSetHot(HWND strip, int item)
{
    if (item != s_hot) { s_hot = item; InvalidateRect(strip, NULL, TRUE); }
}

static void StripLeaveKeys(HWND strip)
{
    if (!s_keyMode) return;
    s_keyMode = FALSE;
    StripSetHot(strip, -1);
    if (GetFocus() == strip) SetFocus(s_prevFocus);
}

static void StripInvoke(HWND strip, int item)
{
    RECT  rc;
    HMENU menu;
    UINT  cmd;

    if (!g_guiEnabled) return;
    if (item == 1) {
        StripLeaveKeys(strip);
        StripSetHot(strip, -1);
        PostMessageW(g_main, WM_COMMAND, IDM_ABOUT, 0);
        return;
    }
    StripSetHot(strip, 0);
    UpdateWindow(strip);
    StripItemRect(strip, 0, &rc);
    MapWindowPoints(strip, NULL, (POINT *)&rc, 2);
    menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, IDM_ENGLISH, g_lang->english);
    AppendMenuW(menu, MF_STRING, IDM_ITALIAN, g_lang->italian);
    cmd = (UINT)TrackPopupMenu(menu, TPM_RETURNCMD, rc.left, rc.bottom, 0, g_main, NULL);
    DestroyMenu(menu);
    StripLeaveKeys(strip);
    StripSetHot(strip, -1);
    if (cmd) PostMessageW(g_main, WM_COMMAND, cmd, 0);
}

static LRESULT CALLBACK StripProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    RECT        rc, item;
    HDC         dc;
    POINT       pt;
    int         i;

    switch (msg) {
    case WM_PAINT:
        dc = BeginPaint(h, &ps);
        GetClientRect(h, &rc);
        SelectObject(dc, g_stripFont);
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, GetStockObject(DC_PEN));
        if (h == g_status) {
            SetDCPenColor(dc, RGB(0xD7, 0xD7, 0xD7));
            MoveToEx(dc, 0, 0, NULL);
            LineTo(dc, rc.right, 0);
            SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
            SetRect(&item, 4, 4, rc.right, rc.bottom);
            DrawTextW(dc, g_lang->status, -1, &item, DT_SINGLELINE | DT_NOPREFIX);
            DrawTextW(dc, g_lang->status, -1, &item, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
            SetRect(&item, item.right + 7, 4, rc.right, rc.bottom);
            DrawTextW(dc, g_running ? g_lang->running : g_lang->idle, -1, &item, DT_SINGLELINE | DT_NOPREFIX);
        } else {
            SetDCPenColor(dc, RGB(0xF4, 0xF7, 0xFC));
            MoveToEx(dc, 0, rc.bottom - 2, NULL);
            LineTo(dc, rc.right, rc.bottom - 2);
            SetDCPenColor(dc, RGB(0xFF, 0xFF, 0xFF));
            MoveToEx(dc, 0, rc.bottom - 1, NULL);
            LineTo(dc, rc.right, rc.bottom - 1);
            for (i = 0; i < 2; i++) {
                BOOL hot = i == s_hot && g_guiEnabled;
                StripItemRect(h, i, &item);
                if (hot) FillRect(dc, &item, GetSysColorBrush(COLOR_HIGHLIGHT));
                SetTextColor(dc, GetSysColor(!g_guiEnabled ? COLOR_GRAYTEXT : hot ? COLOR_HIGHLIGHTTEXT : COLOR_MENUTEXT));
                item.left += 9;
                DrawTextW(dc, i ? g_lang->about : g_lang->language, -1, &item, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
            }
        }
        EndPaint(h, &ps);
        return 0;

    case WM_MOUSEMOVE:
        if (h == g_strip && !s_keyMode) {
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, h, 0 };
            pt.x = GET_X_LPARAM(lp); pt.y = GET_Y_LPARAM(lp);
            StripSetHot(h, StripHit(h, pt));
            TrackMouseEvent(&tme);
        }
        return 0;

    case WM_MOUSELEAVE:
        if (!s_keyMode) StripSetHot(h, -1);
        return 0;

    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
        if (h == g_strip) {
            pt.x = GET_X_LPARAM(lp); pt.y = GET_Y_LPARAM(lp);
            i = StripHit(h, pt);
            /* A drop-down opens on press, a plain item acts on release */
            if (i == (msg == WM_LBUTTONDOWN ? 0 : 1)) StripInvoke(h, i);
        }
        return 0;

    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS;

    case WM_KILLFOCUS:
        if (s_keyMode) { s_keyMode = FALSE; StripSetHot(h, -1); }
        return 0;

    case WM_KEYDOWN:
        if (!s_keyMode) return 0;
        switch (wp) {
        case VK_LEFT: case VK_RIGHT: case VK_TAB: StripSetHot(h, s_hot ? 0 : 1); break;
        case VK_DOWN: if (s_hot == 0) StripInvoke(h, 0); break;
        case VK_RETURN: StripInvoke(h, s_hot); break;
        case VK_ESCAPE: StripLeaveKeys(h); break;
        }
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* ---------------------------------------------------------------- tray icon */

static void TrayFill(NOTIFYICONDATAW *nid, UINT flags)
{
    ZeroMemory(nid, sizeof *nid);
    nid->cbSize = sizeof *nid;
    nid->hWnd = g_main;
    nid->uID = TRAY_ID;
    nid->uFlags = flags;
}

static void TrayAdd(void)
{
    NOTIFYICONDATAW nid;
    TrayFill(&nid, NIF_MESSAGE | NIF_ICON | NIF_TIP);
    nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(2), IMAGE_ICON,
                GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    StringCchCopyW(nid.szTip, ARRAYSIZE(nid.szTip), L"Automatic mouse mover running");
    Shell_NotifyIconW(NIM_ADD, &nid);
}

static void TraySetVisible(BOOL visible)
{
    NOTIFYICONDATAW nid;
    if (visible == g_trayVisible) return;
    g_trayVisible = visible;
    if (visible) {
        TrayAdd();
    } else {
        TrayFill(&nid, 0);
        Shell_NotifyIconW(NIM_DELETE, &nid);
    }
}

static void TrayBalloon(void)
{
    NOTIFYICONDATAW nid;
    if (!g_trayVisible) return;
    TrayFill(&nid, NIF_INFO);
    nid.dwInfoFlags = NIIF_INFO;
    nid.uTimeout = 500;
    StringCchCopyW(nid.szInfoTitle, ARRAYSIZE(nid.szInfoTitle), APP_NAME);
    StringCchCopyW(nid.szInfo, ARRAYSIZE(nid.szInfo), g_lang->balloon);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

static void TrayMenu(void)
{
    POINT pt;
    UINT  cmd;
    HMENU menu = CreatePopupMenu();

    AppendMenuW(menu, MF_STRING, IDM_OPEN, g_lang->open);
    AppendMenuW(menu, MF_STRING, IDM_CLOSE, g_lang->close);
    GetCursorPos(&pt);
    SetForegroundWindow(g_main);
    cmd = (UINT)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_main, NULL);
    PostMessageW(g_main, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (cmd) SendMessageW(g_main, WM_COMMAND, cmd, 0);
}

/* A window owned by a hidden one has no taskbar button (WinForms does the same) */
static void SetShowInTaskbar(BOOL show)
{
    LONG_PTR ex = GetWindowLongPtrW(g_main, GWL_EXSTYLE);
    SetWindowLongPtrW(g_main, GWL_EXSTYLE, show ? ex | WS_EX_APPWINDOW : ex & ~WS_EX_APPWINDOW);
    SetWindowLongPtrW(g_main, GWLP_HWNDPARENT, show ? 0 : (LONG_PTR)g_owner);
}

static void MinimizeWindowToTray(void)
{
    ShowWindow(g_main, SW_HIDE);
    SetShowInTaskbar(FALSE);
    TraySetVisible(IsChecked(g_showIcon));
    TrayBalloon();
}

static void RestoreWindowFromTray(void)
{
    TraySetVisible(FALSE);
    ShowWindow(g_main, SW_HIDE);        /* the taskbar only notices the change on show */
    SetShowInTaskbar(TRUE);
    ShowWindow(g_main, SW_SHOWNORMAL);
    SetForegroundWindow(g_main);
}

/* ----------------------------------------------------------------- settings */

static void InitSettingsPath(void)
{
    WCHAR dir[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", dir, ARRAYSIZE(dir));
    if (n == 0 || n >= ARRAYSIZE(dir)) return;
    if (FAILED(StringCchCatW(dir, ARRAYSIZE(dir), L"\\AutoMouseMover"))) return;
    CreateDirectoryW(dir, NULL);
    if (FAILED(StringCchPrintfW(g_ini, ARRAYSIZE(g_ini), L"%s\\settings.ini", dir))) g_ini[0] = 0;
}

static int  ReadSetting(const WCHAR *key, int def)
{
    return g_ini[0] ? (int)GetPrivateProfileIntW(L"Settings", key, def, g_ini) : def;
}

static void WriteSetting(const WCHAR *key, int value)
{
    WCHAR text[16];
    if (!g_ini[0]) return;
    StringCchPrintfW(text, ARRAYSIZE(text), L"%d", value);
    WritePrivateProfileStringW(L"Settings", key, text, g_ini);
}

static void OnMinimizeChanged(void)
{
    BOOL on = IsChecked(g_minimize);
    EnableWindow(g_showIcon, on);
    SetChecked(g_showIcon, on);
}

static void SetMinimizeChecked(BOOL on)
{
    if (IsChecked(g_minimize) == on) return;
    SetChecked(g_minimize, on);
    OnMinimizeChanged();
}

static void LoadSettings(void)
{
    int  period = ReadSetting(L"MovingPeriod", DEF_PERIOD);
    int  pixel  = ReadSetting(L"MovingPixel", DEF_PIXEL);
    BOOL click  = ReadSetting(L"LeftClickAfterMoving", 0) != 0;
    BOOL tray   = ReadSetting(L"MinimizeToTrayBar", 1) != 0;
    BOOL icon   = ReadSetting(L"ShowTrayBarIcon", 1) != 0;
    BOOL startMin = ReadSetting(L"StartMinimized", 1) != 0;

    if (period < PERIOD_MIN || period > PERIOD_MAX || pixel < PIXEL_MIN || pixel > PIXEL_MAX) {
        /* SettingsHelper.LoadDefault(): here the original turns the left click on */
        period = DEF_PERIOD; pixel = DEF_PIXEL;
        click = tray = icon = startMin = TRUE;
    }
    NumSet(&g_period, period);
    NumSet(&g_pixel, pixel);
    SetChecked(g_leftClick, click);
    SetMinimizeChecked(tray);
    SetChecked(g_showIcon, icon);
    SetChecked(g_startMin, startMin);
}

static void SaveSettings(void)
{
    WriteSetting(L"MovingPeriod", NumGet(&g_period));
    WriteSetting(L"MovingPixel", NumGet(&g_pixel));
    WriteSetting(L"LeftClickAfterMoving", IsChecked(g_leftClick));
    WriteSetting(L"MinimizeToTrayBar", IsChecked(g_minimize));
    WriteSetting(L"ShowTrayBarIcon", IsChecked(g_showIcon));
    WriteSetting(L"StartMinimized", IsChecked(g_startMin));
}

/* -------------------------------------------------------------- main window */

static void SetGuiEnabled(BOOL on)
{
    HWND focus = GetFocus();

    g_guiEnabled = on;
    NumEnable(&g_period, on);
    NumEnable(&g_pixel, on);
    EnableWindow(g_leftClick, on);
    EnableWindow(g_minimize, on);
    EnableWindow(g_startMin, on);
    EnableWindow(g_showIcon, on && IsChecked(g_minimize));
    EnableWindow(g_start, on);
    EnableWindow(g_stop, !on);
    InvalidateRect(g_strip, NULL, TRUE);
    /* Do not leave the focus on a control that has just been disabled */
    if (focus && IsChild(g_main, focus) && !IsWindowEnabled(focus))
        SetFocus(on ? g_minimize : g_stop);
}

static void SetRunning(BOOL running)
{
    g_running = running;
    InvalidateRect(g_status, NULL, TRUE);
}

static void Start(void)
{
    int period = NumGet(&g_period), pixels = NumGet(&g_pixel);

    SetGuiEnabled(FALSE);
    SetRunning(TRUE);
    if (IsChecked(g_minimize)) MinimizeWindowToTray();
    MoverInitialize(pixels, IsChecked(g_leftClick));
    SetTimer(g_main, TIMER_CURSOR, (UINT)period * 1000, NULL);
}

static void Stop(void)
{
    KillTimer(g_main, TIMER_CURSOR);
    SetRunning(FALSE);
    SetGuiEnabled(TRUE);
}

/* Creation order is the tab order */
static void CreateControls(void)
{
    const LANGUAGE *l = g_lang;
    const DWORD button = WS_TABSTOP | BS_PUSHBUTTON | BS_NOTIFY;
    const DWORD check  = WS_TABSTOP | BS_AUTOCHECKBOX;
    RECT nudge = { 0, 0, 3, 0 };        /* WinForms centers these texts 1 pixel further left */

    g_start = AddControl(g_main, L"BUTTON", l->start, button, 18, l->buttonY[0], 88, 26, IDC_START);
    AddLabel(g_main, l->time, 14, 44);
    AddLabel(g_main, l->pixel, 14, 74);
    NumCreate(&g_pixel);
    NumCreate(&g_period);
    AddLabel(g_main, l->seconds, l->secondsX, 44);
    g_stop = AddControl(g_main, L"BUTTON", l->stop, button | WS_DISABLED, l->stopX, l->buttonY[1], 88, 26, IDC_STOP);
    g_minimize  = AddControl(g_main, L"BUTTON", l->minimize, check, 18, 126, l->minimizeW, 19, IDC_MINIMIZE);
    g_showIcon  = AddControl(g_main, L"BUTTON", l->showIcon, check, 18, 151, l->showIconW, 19, IDC_SHOWICON);
    g_startMin  = AddControl(g_main, L"BUTTON", l->startMin, check, 18, 176, l->startMinW, 19, IDC_STARTMIN);
    g_leftClick = AddControl(g_main, L"BUTTON", l->leftClick, check, 18, 101, l->leftClickW, 19, IDC_LEFTCLICK);
    g_strip  = AddControl(g_main, L"AmmStrip", L"", 0, 0, 0, l->clientW, 24, -1);
    g_status = AddControl(g_main, L"AmmStrip", L"", 0, 0, l->statusY, l->clientW, 22, -1);
    SetChecked(g_minimize, TRUE);
    SetChecked(g_showIcon, TRUE);
    SetChecked(g_startMin, TRUE);
    SendMessageW(g_start, BCM_SETTEXTMARGIN, 0, (LPARAM)&nudge);
    SendMessageW(g_stop, BCM_SETTEXTMARGIN, 0, (LPARAM)&nudge);
}

static void SetLanguage(const LANGUAGE *lang)
{
    RECT rc = { 0, 0, lang->clientW, lang->clientH };
    BOOL tray = IsChecked(g_minimize), icon = IsChecked(g_showIcon), startMin = IsChecked(g_startMin);
    HWND child;

    NumGet(&g_period);
    NumGet(&g_pixel);
    SendMessageW(g_main, WM_SETREDRAW, FALSE, 0);
    SetFocus(g_main);
    while ((child = GetWindow(g_main, GW_CHILD)) != NULL) DestroyWindow(child);
    g_lang = lang;
    AdjustWindowRectEx(&rc, (DWORD)GetWindowLongPtrW(g_main, GWL_STYLE) & ~WS_VISIBLE, FALSE, 0);
    SetWindowPos(g_main, NULL, 0, 0, rc.right - rc.left, rc.bottom - rc.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    /* As in the original, the left click box is not carried over: it is cleared */
    CreateControls();
    SetMinimizeChecked(tray);
    SetChecked(g_showIcon, icon);
    SetChecked(g_startMin, startMin);
    SendMessageW(g_main, WM_SETREDRAW, TRUE, 0);
    RedrawWindow(g_main, NULL, NULL, RDW_ERASE | RDW_FRAME | RDW_INVALIDATE | RDW_ALLCHILDREN);
}

/* ------------------------------------------------------------- about window */

static LRESULT CALLBACK AboutProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_CLOSE) {
            if (HIWORD(wp) == BN_CLICKED) SendMessageW(h, WM_CLOSE, 0, 0);
            else MarkDefaultButton((HWND)lp, HIWORD(wp));
        }
        return 0;
    case WM_CTLCOLORSTATIC:
        SetBkColor((HDC)wp, GetSysColor(COLOR_BTNFACE));
        return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
    case WM_CLOSE:
        EnableWindow(g_main, TRUE);     /* before the close, so that it gets the activation */
        DestroyWindow(h);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void ShowAbout(void)
{
    const DWORD style = WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, ex = WS_EX_APPWINDOW | WS_EX_CONTROLPARENT;
    MONITORINFO mi = { sizeof mi };
    RECT rc = { 0, 0, 267, 156 }, m;
    int  w, h, x, y;
    HWND about, close;
    MSG  msg;

    AdjustWindowRectEx(&rc, style, FALSE, ex);
    w = rc.right - rc.left; h = rc.bottom - rc.top;
    GetWindowRect(g_main, &m);
    GetMonitorInfoW(MonitorFromWindow(g_main, MONITOR_DEFAULTTONEAREST), &mi);
    x = (m.left + m.right - w) / 2;
    y = (m.top + m.bottom - h) / 2;
    if (x + w > mi.rcWork.right)  x = mi.rcWork.right - w;
    if (y + h > mi.rcWork.bottom) y = mi.rcWork.bottom - h;
    if (x < mi.rcWork.left) x = mi.rcWork.left;
    if (y < mi.rcWork.top)  y = mi.rcWork.top;

    about = CreateWindowExW(ex, L"AmmAbout", L"About", style, x, y, w, h, g_main, NULL, g_inst, NULL);
    if (!about) return;
    SetWindowIcons(about);
    AddLabel(about, APP_NAME, 14, 10);
    AddLabel(about, g_lang->version, 14, 36);
    AddLabel(about, L"Copyright © Emanuele Bellocchia 2025", 14, 61);
    AddLabel(about, g_lang->rights, 14, 86);
    close = AddControl(about, L"BUTTON", L"Close", WS_TABSTOP | BS_PUSHBUTTON | BS_NOTIFY, 92, 118, 88, 26, IDC_CLOSE);
    EnableWindow(g_main, FALSE);
    ShowWindow(about, SW_SHOW);
    SetFocus(close);
    while (IsWindow(about)) {
        int r = GetMessageW(&msg, NULL, 0, 0);
        if (r <= 0) { if (r == 0) PostQuitMessage((int)msg.wParam); break; }
        if (!IsDialogMessageW(about, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
}

/* ------------------------------------------------------------- window procs */

static LRESULT CALLBACK MainProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    static HWND lastFocus;
    PAINTSTRUCT ps;

    if (msg == g_taskbarCreated && msg) {       /* Explorer restarted */
        if (g_trayVisible) TrayAdd();
        return 0;
    }
    switch (msg) {
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_START:
        case IDC_STOP:
            if (HIWORD(wp) != BN_CLICKED) MarkDefaultButton((HWND)lp, HIWORD(wp));
            else if (LOWORD(wp) == IDC_START) Start();
            else Stop();
            break;
        case IDC_MINIMIZE: if (HIWORD(wp) == BN_CLICKED) OnMinimizeChanged(); break;
        case IDC_PIXEL:    if (HIWORD(wp) == EN_KILLFOCUS) NumGet(&g_pixel); break;
        case IDC_PERIOD:   if (HIWORD(wp) == EN_KILLFOCUS) NumGet(&g_period); break;
        case IDM_ABOUT:    ShowAbout(); break;
        case IDM_ENGLISH:  SetLanguage(&LANG_EN); break;
        case IDM_ITALIAN:  SetLanguage(&LANG_IT); break;
        case IDM_OPEN:     RestoreWindowFromTray(); break;
        case IDM_CLOSE:    KillTimer(h, TIMER_CURSOR); SendMessageW(h, WM_CLOSE, 0, 0); break;
        }
        return 0;

    case WM_NOTIFY: {
        const NMHDR *nm = (const NMHDR *)lp;
        if (nm->code == NM_CUSTOMDRAW &&
            (nm->hwndFrom == g_leftClick || nm->hwndFrom == g_minimize || nm->hwndFrom == g_showIcon ||
             nm->hwndFrom == g_startMin))
            return DrawCheckBox((const NMCUSTOMDRAW *)lp);
        return 0;
    }

    case WM_TIMER:
        if (wp == TIMER_CURSOR) MoverMoveMouse();
        return 0;

    case WM_TRAY:
        if (lp == WM_LBUTTONDBLCLK || lp == WM_RBUTTONDBLCLK || lp == WM_MBUTTONDBLCLK) RestoreWindowFromTray();
        else if (lp == WM_RBUTTONUP && IsWindowEnabled(h)) TrayMenu();
        return 0;

    case WM_SIZE:
        /* While running, minimizing always goes to the tray */
        if (wp == SIZE_MINIMIZED && g_running) MinimizeWindowToTray();
        return 0;

    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_KEYMENU && lp == 0) {       /* Alt or F10 */
            if (g_guiEnabled) {
                s_prevFocus = GetFocus();
                SetFocus(g_strip);
                s_keyMode = TRUE;
                StripSetHot(g_strip, 0);
            }
            return 0;
        }
        break;

    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) {
            HWND f = GetFocus();
            if (f && IsChild(h, f)) lastFocus = f == g_strip ? s_prevFocus : f;
        } else if (!HIWORD(wp)) {
            if (!lastFocus || !IsChild(h, lastFocus) || !IsWindowEnabled(lastFocus))
                lastFocus = g_guiEnabled ? g_start : g_stop;
            SetFocus(lastFocus);
        }
        return 0;

    case WM_PAINT:
        BeginPaint(h, &ps);
        NumPaintFrame(ps.hdc, &g_pixel);
        NumPaintFrame(ps.hdc, &g_period);
        EndPaint(h, &ps);
        return 0;

    case WM_CTLCOLORSTATIC:                 /* labels, check boxes and disabled edits */
        SetBkColor((HDC)wp, GetSysColor(COLOR_BTNFACE));
        if ((HWND)lp == g_pixel.edit || (HWND)lp == g_period.edit)
            SetTextColor((HDC)wp, GetSysColor(COLOR_GRAYTEXT));
        return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);

    case WM_ENDSESSION:
        if (wp) { SaveSettings(); TraySetVisible(FALSE); }
        return 0;

    case WM_CLOSE:
        SaveSettings();
        DestroyWindow(h);
        return 0;

    case WM_DESTROY:
        KillTimer(h, TIMER_CURSOR);
        TraySetVisible(FALSE);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void RegisterWindowClass(const WCHAR *name, WNDPROC proc)
{
    WNDCLASSEXW wc = { sizeof wc };
    wc.lpfnWndProc = proc;
    wc.hInstance = g_inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = name;
    RegisterClassExW(&wc);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdLine, int show)
{
    const DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_STANDARD_CLASSES | ICC_UPDOWN_CLASS };
    MONITORINFO mi = { sizeof mi };
    POINT cursor = { 0, 0 };
    RECT  rc = { 0 };
    MSG   msg;
    int   w, h;

    (void)prev; (void)cmdLine; (void)show;
    g_inst = inst;
    InitCommonControlsEx(&icc);
    RegisterWindowClass(L"AmmMain", MainProc);
    RegisterWindowClass(L"AmmAbout", AboutProc);
    RegisterWindowClass(L"AmmStrip", StripProc);
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_font = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                         CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_stripFont = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_lang = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_ITALIAN ? &LANG_IT : &LANG_EN;
    InitSettingsPath();

    /* Centered on the monitor the mouse is on */
    rc.right = g_lang->clientW; rc.bottom = g_lang->clientH;
    AdjustWindowRectEx(&rc, style, FALSE, WS_EX_CONTROLPARENT);
    w = rc.right - rc.left; h = rc.bottom - rc.top;
    GetCursorPos(&cursor);
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &mi);
    g_owner = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    g_main = CreateWindowExW(WS_EX_CONTROLPARENT | WS_EX_APPWINDOW, L"AmmMain", APP_NAME, style,
                             max(mi.rcWork.left, mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - w) / 2),
                             max(mi.rcWork.top,  mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - h) / 2),
                             w, h, NULL, NULL, inst, NULL);
    if (!g_main) return 1;
    SetWindowIcons(g_main);
    CreateControls();
    LoadSettings();

    /* Starts by itself */
    Start();
    if (!IsChecked(g_startMin)) {
        /* As in the original: the window is shown even if minimizing to the tray,
           it only loses its taskbar button */
        ShowWindow(g_main, SW_SHOWNORMAL);
    } else if (!IsChecked(g_minimize)) {
        MinimizeWindowToTray();     /* otherwise Start() has just done it */
    }

    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(g_main, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    DestroyWindow(g_owner);
    return (int)msg.wParam;
}
