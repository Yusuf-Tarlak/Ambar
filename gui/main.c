/* Ambar Studio — a small Win32 front-end over the Ambar engine. */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/exec.h"
#include "../src/parser.h"
#include "../src/storage.h"

#define ID_TABLES  100
#define ID_EDITOR  101
#define ID_GRID    102
#define ID_RUN     103
#define ID_STATUS  104

#define IDM_NEW    200
#define IDM_OPEN   201
#define IDM_EXIT   202
#define IDM_RUN    210
#define IDM_ABOUT  220

#define SIDEBAR_W  200
#define EDITOR_H   150
#define RUNBAR_H   34

static Db   *g_db;
static char  g_path[MAX_PATH] = "ambar.db";
static HWND  g_tables, g_editor, g_grid, g_run, g_status;
static HFONT g_mono, g_ui;

static void set_status(const char *msg)
{
    SendMessageA(g_status, SB_SETTEXTA, 0, (LPARAM)msg);
}

static void set_title(HWND wnd)
{
    char title[MAX_PATH + 32];
    snprintf(title, sizeof title, "Ambar Studio \x97 %s", g_path);
    SetWindowTextA(wnd, title);
}

static void refresh_tables(void)
{
    SendMessageA(g_tables, LB_RESETCONTENT, 0, 0);
    for (uint32_t i = 0; i < g_db->hdr.num_tables; i++)
        SendMessageA(g_tables, LB_ADDSTRING, 0,
                     (LPARAM)g_db->hdr.tables[i].name);
}

static void clear_grid(void)
{
    SendMessageA(g_grid, LVM_DELETEALLITEMS, 0, 0);
    while (SendMessageA(g_grid, LVM_DELETECOLUMN, 0, 0))
        ;
}

static void show_result(const Result *r)
{
    clear_grid();
    for (uint32_t j = 0; j < r->ncols; j++) {
        LVCOLUMNA col = {0};
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        col.pszText = (char *)r->cols[j].name;
        col.cx = 130;
        col.fmt = r->cols[j].type == COL_INT ? LVCFMT_RIGHT : LVCFMT_LEFT;
        SendMessageA(g_grid, LVM_INSERTCOLUMNA, j, (LPARAM)&col);
    }
    for (uint32_t i = 0; i < r->nrows; i++) {
        LVITEMA it = {0};
        it.mask = LVIF_TEXT;
        it.iItem = (int)i;
        it.pszText = r->cells[(size_t)i * r->ncols];
        SendMessageA(g_grid, LVM_INSERTITEMA, 0, (LPARAM)&it);
        for (uint32_t j = 1; j < r->ncols; j++) {
            it.iSubItem = (int)j;
            it.pszText = r->cells[(size_t)i * r->ncols + j];
            SendMessageA(g_grid, LVM_SETITEMTEXTA, i, (LPARAM)&it);
        }
    }
}

static void run_query(HWND wnd)
{
    int len = GetWindowTextLengthA(g_editor);
    char *sql = malloc((size_t)len + 1);
    if (!sql)
        return;
    GetWindowTextA(g_editor, sql, len + 1);

    Statement *st = malloc(sizeof *st);
    if (!st) {
        free(sql);
        return;
    }

    char status[512] = "";
    size_t spos = 0;
    Result last_table = {0};
    bool have_table = false;
    char err[256];

    const char *p = sql;
    for (;;) {
        while (*p && isspace((unsigned char)*p))
            p++;
        if (!*p)
            break;
        const char *rest = parse_statement(p, st, err, sizeof err);
        if (!rest) {
            snprintf(status, sizeof status, "Error: %s", err);
            MessageBoxA(wnd, err, "SQL error", MB_OK | MB_ICONERROR);
            break;
        }
        if (st->type != STMT_NONE) {
            Result res;
            if (!exec_statement(g_db, st, &res)) {
                snprintf(status, sizeof status, "Error: %s", res.msg);
                MessageBoxA(wnd, res.msg, "SQL error", MB_OK | MB_ICONERROR);
                result_free(&res);
                break;
            }
            if (!db_flush(g_db, err, sizeof err)) {
                snprintf(status, sizeof status, "Error: %s", err);
                MessageBoxA(wnd, err, "I/O error", MB_OK | MB_ICONERROR);
                result_free(&res);
                break;
            }
            if (res.is_table) {
                if (have_table)
                    result_free(&last_table);
                last_table = res; /* keep; freed below or on next SELECT */
                have_table = true;
                spos += (size_t)snprintf(status + spos,
                                         sizeof status - spos,
                                         "%s(%u row%s)  ",
                                         spos ? "| " : "",
                                         res.nrows,
                                         res.nrows == 1 ? "" : "s");
            } else {
                spos += (size_t)snprintf(status + spos,
                                         sizeof status - spos, "%s%s  ",
                                         spos ? "| " : "", res.msg);
                result_free(&res);
            }
            if (spos >= sizeof status)
                spos = sizeof status - 1;
        }
        p = rest;
    }

    if (have_table) {
        show_result(&last_table);
        result_free(&last_table);
    }
    if (status[0])
        set_status(status);
    refresh_tables();
    free(st);
    free(sql);
}

static void switch_db(HWND wnd, const char *path)
{
    char err[256];
    Db *nd = db_open(path, err, sizeof err);
    if (!nd) {
        MessageBoxA(wnd, err, "Cannot open database", MB_OK | MB_ICONERROR);
        return;
    }
    db_close(g_db);
    g_db = nd;
    snprintf(g_path, sizeof g_path, "%s", path);
    set_title(wnd);
    refresh_tables();
    clear_grid();
    set_status("Database opened.");
}

static void choose_db(HWND wnd, bool create_new)
{
    char file[MAX_PATH] = "";
    OPENFILENAMEA ofn = {0};
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = wnd;
    ofn.lpstrFilter = "Ambar database (*.db)\0*.db\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = sizeof file;
    ofn.lpstrDefExt = "db";
    if (create_new) {
        ofn.Flags = OFN_OVERWRITEPROMPT;
        if (!GetSaveFileNameA(&ofn))
            return;
        DeleteFileA(file); /* user confirmed overwrite; start fresh */
    } else {
        ofn.Flags = OFN_FILEMUSTEXIST;
        if (!GetOpenFileNameA(&ofn))
            return;
    }
    switch_db(wnd, file);
}

static void select_table(HWND wnd)
{
    int i = (int)SendMessageA(g_tables, LB_GETCURSEL, 0, 0);
    if (i == LB_ERR)
        return;
    char name[MAX_IDENT];
    if (SendMessageA(g_tables, LB_GETTEXTLEN, i, 0) >= MAX_IDENT)
        return;
    SendMessageA(g_tables, LB_GETTEXT, i, (LPARAM)name);
    char sql[MAX_IDENT + 32];
    snprintf(sql, sizeof sql, "SELECT * FROM %s;", name);
    SetWindowTextA(g_editor, sql);
    run_query(wnd);
}

static void layout(HWND wnd)
{
    RECT rc, sb;
    GetClientRect(wnd, &rc);
    SendMessageA(g_status, WM_SIZE, 0, 0);
    GetWindowRect(g_status, &sb);
    int sbh = sb.bottom - sb.top;
    int w = rc.right, h = rc.bottom - sbh;
    int x = SIDEBAR_W + 5;

    MoveWindow(g_tables, 0, 0, SIDEBAR_W, h, TRUE);
    MoveWindow(g_editor, x, 0, w - x, EDITOR_H, TRUE);
    MoveWindow(g_run, x, EDITOR_H + 4, 130, RUNBAR_H - 8, TRUE);
    MoveWindow(g_grid, x, EDITOR_H + RUNBAR_H, w - x,
               h - EDITOR_H - RUNBAR_H, TRUE);
}

static LRESULT CALLBACK wnd_proc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        g_tables = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", NULL,
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY,
            0, 0, 0, 0, wnd, (HMENU)ID_TABLES, NULL, NULL);
        g_editor = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", NULL,
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE |
            ES_AUTOVSCROLL | ES_WANTRETURN,
            0, 0, 0, 0, wnd, (HMENU)ID_EDITOR, NULL, NULL);
        g_run = CreateWindowExA(0, "BUTTON", "Run (F5)",
            WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
            0, 0, 0, 0, wnd, (HMENU)ID_RUN, NULL, NULL);
        g_grid = CreateWindowExA(WS_EX_CLIENTEDGE, WC_LISTVIEWA, NULL,
            WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SHOWSELALWAYS,
            0, 0, 0, 0, wnd, (HMENU)ID_GRID, NULL, NULL);
        g_status = CreateWindowExA(0, STATUSCLASSNAMEA, NULL,
            WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
            0, 0, 0, 0, wnd, (HMENU)ID_STATUS, NULL, NULL);

        SendMessageA(g_grid, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                     LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES |
                     LVS_EX_DOUBLEBUFFER);

        g_ui = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        g_mono = CreateFontA(-16, 0, 0, 0, FW_NORMAL, 0, 0, 0,
                             DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                             "Consolas");
        SendMessageA(g_tables, WM_SETFONT, (WPARAM)g_ui, TRUE);
        SendMessageA(g_editor, WM_SETFONT, (WPARAM)g_mono, TRUE);
        SendMessageA(g_run, WM_SETFONT, (WPARAM)g_ui, TRUE);
        SendMessageA(g_grid, WM_SETFONT, (WPARAM)g_ui, TRUE);

        refresh_tables();
        set_status("Ready. Write SQL and press F5.");
        return 0;
    }
    case WM_SIZE:
        layout(wnd);
        return 0;
    case WM_SETFOCUS:
        SetFocus(g_editor);
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_RUN:
        case IDM_RUN:
            run_query(wnd);
            return 0;
        case IDM_NEW:
            choose_db(wnd, true);
            return 0;
        case IDM_OPEN:
            choose_db(wnd, false);
            return 0;
        case IDM_EXIT:
            DestroyWindow(wnd);
            return 0;
        case IDM_ABOUT:
            MessageBoxA(wnd,
                "Ambar Studio v" AMBAR_VERSION "\n\n"
                "A tiny SQL database engine written from scratch in C,\n"
                "with zero dependencies.\n\n"
                "github.com/Yusuf-Tarlak/Ambar",
                "About Ambar Studio", MB_OK | MB_ICONINFORMATION);
            return 0;
        case ID_TABLES:
            if (HIWORD(wp) == LBN_DBLCLK)
                select_table(wnd);
            return 0;
        }
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(wnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    (void)prev;
    (void)cmdline;

    if (__argc > 1)
        snprintf(g_path, sizeof g_path, "%s", __argv[1]);

    char err[256];
    g_db = db_open(g_path, err, sizeof err);
    if (!g_db) {
        MessageBoxA(NULL, err, "Ambar Studio", MB_OK | MB_ICONERROR);
        return 1;
    }

    INITCOMMONCONTROLSEX icc = { sizeof icc,
                                 ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES };
    InitCommonControlsEx(&icc);

    WNDCLASSA wc = {0};
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = "AmbarStudio";
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    RegisterClassA(&wc);

    HMENU bar = CreateMenu();
    HMENU mfile = CreatePopupMenu();
    AppendMenuA(mfile, MF_STRING, IDM_NEW, "&New Database...");
    AppendMenuA(mfile, MF_STRING, IDM_OPEN, "&Open Database...");
    AppendMenuA(mfile, MF_SEPARATOR, 0, NULL);
    AppendMenuA(mfile, MF_STRING, IDM_EXIT, "E&xit");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)mfile, "&File");
    HMENU mquery = CreatePopupMenu();
    AppendMenuA(mquery, MF_STRING, IDM_RUN, "&Execute\tF5");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)mquery, "&Query");
    HMENU mhelp = CreatePopupMenu();
    AppendMenuA(mhelp, MF_STRING, IDM_ABOUT, "&About");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)mhelp, "&Help");

    HWND wnd = CreateWindowExA(0, "AmbarStudio", "Ambar Studio",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 960, 640,
        NULL, bar, inst, NULL);
    set_title(wnd);
    ShowWindow(wnd, show);

    ACCEL acc = { FVIRTKEY, VK_F5, IDM_RUN };
    HACCEL hacc = CreateAcceleratorTableA(&acc, 1);

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        if (!TranslateAcceleratorA(wnd, hacc, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    db_close(g_db);
    return 0;
}
