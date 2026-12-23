/* Mouse moving logic (port of AutomaticMouseMover.cs and CursorHelper.cs). MIT license, see LICENSE. */
#include "mover.h"

#ifdef MOVER_TEST
#include "mover_test_hooks.h"
#endif

static POINT s_last;
static int   s_pixels = 5;
static BOOL  s_forward = TRUE;
static BOOL  s_leftClick;

static POINT CurrentPosition(void)
{
    POINT p;
    if (!GetCursorPos(&p)) { p.x = -1; p.y = -1; }
    return p;
}

static BOOL SendMouse(LONG x, LONG y, DWORD flags)
{
    INPUT in;
    ZeroMemory(&in, sizeof in);
    in.type = INPUT_MOUSE;
    in.mi.dx = x;
    in.mi.dy = y;
    in.mi.dwFlags = flags;
    return SendInput(1, &in, sizeof in) != 0;
}

typedef struct { POINT pos; RECT bounds; BOOL found; } SCREENSEARCH;

/* First monitor holding the cursor; the edges are inclusive, as in the original */
static BOOL CALLBACK FindScreen(HMONITOR mon, HDC dc, LPRECT rc, LPARAM lp)
{
    SCREENSEARCH *s = (SCREENSEARCH *)lp;
    (void)mon; (void)dc;
    if (s->pos.x >= rc->left && s->pos.x <= rc->right &&
        s->pos.y >= rc->top  && s->pos.y <= rc->bottom) {
        s->bounds = *rc;
        s->found = TRUE;
        return FALSE;
    }
    return TRUE;
}

static void MoveCursor(int delta)
{
    SCREENSEARCH s;
    int dx = delta, dy = delta;

    s.pos = CurrentPosition();
    s.found = FALSE;
    EnumDisplayMonitors(NULL, NULL, FindScreen, (LPARAM)&s);
    if (!s.found) {
        /* Very unlikely: put the cursor back at the center of the screen */
        SendMouse(65536 / 2, 65536 / 2, MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_MOVE);
        return;
    }
    /* Invert the delta if it would put the cursor out of the screen */
    if (s.pos.x + delta < s.bounds.left || s.pos.x + delta > s.bounds.right)  dx = -dx;
    if (s.pos.y + delta < s.bounds.top  || s.pos.y + delta > s.bounds.bottom) dy = -dy;

    SendMouse(dx, dy, MOUSEEVENTF_MOVE);
    if (s_leftClick && SendMouse(0, 0, MOUSEEVENTF_LEFTDOWN))
        SendMouse(0, 0, MOUSEEVENTF_LEFTUP);
}

void MoverInitialize(int pixels, BOOL leftClick)
{
    s_forward = TRUE;
    s_pixels = pixels;
    s_leftClick = leftClick;
    s_last = CurrentPosition();
}

void MoverMoveMouse(void)
{
    POINT cur = CurrentPosition();
    /* Only move if the user has not moved the mouse since the last tick */
    if (cur.x == s_last.x && cur.y == s_last.y) {
        MoveCursor(s_forward ? s_pixels : -s_pixels);
        s_forward = !s_forward;
    }
    s_last = CurrentPosition();
}
