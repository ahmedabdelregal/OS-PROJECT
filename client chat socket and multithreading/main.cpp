// ============================================================
//  TCP Chat Client - Win32 GUI (dark theme)
//
//  Build (MSVC):
//    cl /EHsc /DUNICODE /D_UNICODE chat_gui.cpp /link /SUBSYSTEM:WINDOWS
//
//  Build (MinGW):
//    g++ chat_gui.cpp -o chat_gui.exe -municode -mwindows -static ^
//        -lws2_32 -lcomctl32 -lgdi32 -luxtheme
// ============================================================
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <commctrl.h>
#include <uxtheme.h>

#include <atomic>
#include <string>
#include <thread>

#ifdef _MSC_VER
#pragma comment(lib, "Ws2_32.lib")
#pragma comment(lib, "Comctl32.lib")
#pragma comment(lib, "Gdi32.lib")
#pragma comment(lib, "Uxtheme.lib")
#endif

// ---------------- IDs & messages ----------------
enum {
    ID_IP = 101, ID_PORT, ID_CONNECT, ID_CHAT, ID_INPUT, ID_SEND, ID_STATUS
};
const UINT WM_APP_MSG   = WM_APP + 1;  // lParam = std::wstring*
const UINT WM_APP_STATE = WM_APP + 2;  // wParam: 1 = connected, 0 = ended, lParam: 1 = connect failed, 2 = disconnected

// ---------------- Colors ----------------
const COLORREF C_BG      = RGB(24, 26, 32);
const COLORREF C_PANEL   = RGB(33, 36, 46);
const COLORREF C_TEXT    = RGB(230, 233, 240);
const COLORREF C_MUTED   = RGB(140, 146, 160);
const COLORREF C_ACCENT  = RGB(88, 101, 242);
const COLORREF C_GREEN   = RGB(46, 160, 100);
const COLORREF C_RED     = RGB(215, 65, 70);
const COLORREF C_AMBER   = RGB(240, 175, 60);
const COLORREF C_DISABLE = RGB(58, 62, 74);

// ---------------- Globals ----------------
HWND hMain, hIp, hPort, hConnect, hChat, hInput, hSend, hStatus;
HBRUSH brBg, brPanel;
HFONT fontUi, fontChat;

std::atomic<SOCKET> g_sock(INVALID_SOCKET);
std::thread g_worker;
int g_state = 0;  // 0 = idle, 1 = connecting, 2 = connected (UI thread only)

// ---------------- Helpers ----------------
std::wstring Utf8ToWide(const std::string& s)
{
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::string WideToUtf8(const std::wstring& w)
{
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

std::wstring GetText(HWND h)
{
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, L'\0');
    GetWindowTextW(h, &s[0], n + 1);
    s.resize(n);
    return s;
}

std::wstring Stamp()
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t buf[16];
    wsprintfW(buf, L"[%02d:%02d] ", t.wHour, t.wMinute);
    return buf;
}

void AppendChat(const std::wstring& text)
{
    int len = GetWindowTextLengthW(hChat);
    SendMessageW(hChat, EM_SETSEL, len, len);
    SendMessageW(hChat, EM_REPLACESEL, FALSE, (LPARAM)text.c_str());
    SendMessageW(hChat, WM_VSCROLL, SB_BOTTOM, 0);
}

void AppendSystem(const std::wstring& text)
{
    AppendChat(Stamp() + L"• " + text + L"\r\n");
}

void CloseSock()
{
    SOCKET s = g_sock.exchange(INVALID_SOCKET);
    if (s != INVALID_SOCKET) {
        shutdown(s, SD_BOTH);
        closesocket(s);
    }
}

// ---------------- Network worker thread ----------------
void Worker(std::string ip, int port)
{
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        PostMessageW(hMain, WM_APP_STATE, 0, 1);
        return;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)port);
    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) {
        closesocket(s);
        PostMessageW(hMain, WM_APP_STATE, 0, 1);
        return;
    }

    g_sock = s;

    if (connect(s, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        CloseSock();
        PostMessageW(hMain, WM_APP_STATE, 0, 1);
        return;
    }

    PostMessageW(hMain, WM_APP_STATE, 1, 0);

    char buffer[2048];
    while (true) {
        int n = recv(s, buffer, sizeof(buffer), 0);
        if (n <= 0) break;
        auto* msg = new std::wstring(Utf8ToWide(std::string(buffer, n)));
        PostMessageW(hMain, WM_APP_MSG, 0, (LPARAM)msg);
    }

    CloseSock();
    PostMessageW(hMain, WM_APP_STATE, 0, 2);
}

// ---------------- UI logic ----------------
void UpdateUi()
{
    const wchar_t* btn = (g_state == 0) ? L"Connect" : (g_state == 1 ? L"Cancel" : L"Disconnect");
    SetWindowTextW(hConnect, btn);

    const wchar_t* st = (g_state == 0) ? L"●  Disconnected"
                      : (g_state == 1) ? L"●  Connecting..."
                                       : L"●  Connected";
    SetWindowTextW(hStatus, st);

    EnableWindow(hIp, g_state == 0);
    EnableWindow(hPort, g_state == 0);
    EnableWindow(hInput, g_state == 2);
    EnableWindow(hSend, g_state == 2);

    InvalidateRect(hConnect, nullptr, TRUE);
    InvalidateRect(hSend, nullptr, TRUE);
    InvalidateRect(hStatus, nullptr, TRUE);

    if (g_state == 2) SetFocus(hInput);
}

void StartConnect()
{
    std::string ip = WideToUtf8(GetText(hIp));
    int port = _wtoi(GetText(hPort).c_str());
    if (ip.empty() || port <= 0 || port > 65535) {
        AppendSystem(L"Invalid IP or port.");
        return;
    }

    if (g_worker.joinable()) g_worker.join();

    g_state = 1;
    UpdateUi();
    AppendSystem(L"Connecting to " + Utf8ToWide(ip) + L":" + std::to_wstring(port) + L" ...");
    g_worker = std::thread(Worker, ip, port);
}

void SendMessageNow()
{
    if (g_state != 2) return;

    std::wstring text = GetText(hInput);
    if (text.empty()) return;

    std::string utf8 = WideToUtf8(text);
    SOCKET s = g_sock.load();

    if (s == INVALID_SOCKET ||
        send(s, utf8.c_str(), (int)utf8.size(), 0) == SOCKET_ERROR) {
        AppendSystem(L"Sending failed!");
        return;
    }

    AppendChat(Stamp() + L"You: " + text + L"\r\n");
    SetWindowTextW(hInput, L"");
}

// Enter key in the input box sends the message
LRESULT CALLBACK InputProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR)
{
    if (m == WM_CHAR && w == VK_RETURN) {
        SendMessageNow();
        return 0;
    }
    return DefSubclassProc(h, m, w, l);
}

void DrawButton(DRAWITEMSTRUCT* d)
{
    bool disabled = (d->itemState & ODS_DISABLED) != 0;
    bool pressed  = (d->itemState & ODS_SELECTED) != 0;

    COLORREF base;
    if (d->CtlID == ID_CONNECT)
        base = (g_state == 0) ? C_ACCENT : C_RED;
    else
        base = C_GREEN;

    if (disabled)      base = C_DISABLE;
    else if (pressed)  base = RGB(GetRValue(base) * 3 / 4, GetGValue(base) * 3 / 4, GetBValue(base) * 3 / 4);

    FillRect(d->hDC, &d->rcItem, brBg);

    HBRUSH b = CreateSolidBrush(base);
    HPEN   p = CreatePen(PS_SOLID, 1, base);
    HGDIOBJ ob = SelectObject(d->hDC, b);
    HGDIOBJ op = SelectObject(d->hDC, p);
    RoundRect(d->hDC, d->rcItem.left, d->rcItem.top, d->rcItem.right, d->rcItem.bottom, 12, 12);
    SelectObject(d->hDC, ob);
    SelectObject(d->hDC, op);
    DeleteObject(b);
    DeleteObject(p);

    wchar_t txt[64];
    GetWindowTextW(d->hwndItem, txt, 64);
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, disabled ? C_MUTED : RGB(255, 255, 255));
    HGDIOBJ of = SelectObject(d->hDC, fontUi);
    DrawTextW(d->hDC, txt, -1, &d->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(d->hDC, of);
}

void Layout()
{
    RECT rc;
    GetClientRect(hMain, &rc);
    int W = rc.right, H = rc.bottom, m = 12, h = 30;

    MoveWindow(hIp, m, m, 180, h, TRUE);
    MoveWindow(hPort, m + 188, m, 80, h, TRUE);
    MoveWindow(hConnect, m + 276, m, 120, h, TRUE);
    MoveWindow(hStatus, m, m + h + 8, W - 2 * m, 22, TRUE);

    int top = m + h + 8 + 22 + 8;
    int inputY = H - m - h;
    MoveWindow(hChat, m, top, W - 2 * m, inputY - top - 8, TRUE);
    MoveWindow(hInput, m, inputY, W - 2 * m - 100, h, TRUE);
    MoveWindow(hSend, W - m - 92, inputY, 92, h, TRUE);
}

// ---------------- Window procedure ----------------
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        hMain = hwnd;
        brBg = CreateSolidBrush(C_BG);
        brPanel = CreateSolidBrush(C_PANEL);
        fontUi = CreateFontW(-17, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        fontChat = CreateFontW(-18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

        HINSTANCE hi = GetModuleHandleW(nullptr);

        hIp = CreateWindowExW(0, L"EDIT", L"127.0.0.1", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                              0, 0, 0, 0, hwnd, (HMENU)ID_IP, hi, nullptr);
        hPort = CreateWindowExW(0, L"EDIT", L"8080", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL | ES_NUMBER,
                                0, 0, 0, 0, hwnd, (HMENU)ID_PORT, hi, nullptr);
        hConnect = CreateWindowExW(0, L"BUTTON", L"Connect", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                   0, 0, 0, 0, hwnd, (HMENU)ID_CONNECT, hi, nullptr);
        hStatus = CreateWindowExW(0, L"STATIC", L"●  Disconnected", WS_CHILD | WS_VISIBLE,
                                  0, 0, 0, 0, hwnd, (HMENU)ID_STATUS, hi, nullptr);
        hChat = CreateWindowExW(0, L"EDIT", L"",
                                WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
                                0, 0, 0, 0, hwnd, (HMENU)ID_CHAT, hi, nullptr);
        hInput = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                                 0, 0, 0, 0, hwnd, (HMENU)ID_INPUT, hi, nullptr);
        hSend = CreateWindowExW(0, L"BUTTON", L"Send", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                0, 0, 0, 0, hwnd, (HMENU)ID_SEND, hi, nullptr);

        for (HWND c : {hIp, hPort, hConnect, hStatus, hInput, hSend})
            SendMessageW(c, WM_SETFONT, (WPARAM)fontUi, TRUE);
        SendMessageW(hChat, WM_SETFONT, (WPARAM)fontChat, TRUE);

        SendMessageW(hChat, EM_LIMITTEXT, 0, 0);
        SendMessageW(hChat, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(10, 10));
        SetWindowTheme(hChat, L"DarkMode_Explorer", nullptr);
        SetWindowSubclass(hInput, InputProc, 1, 0);

        UpdateUi();
        AppendSystem(L"Ready. Enter the server IP and port, then press Connect.");
        return 0;
    }

    case WM_SIZE:
        Layout();
        return 0;

    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = 480;
        mm->ptMinTrackSize.y = 400;
        return 0;
    }

    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_CONNECT:
            if (g_state == 0) StartConnect();
            else CloseSock();  // Cancel / Disconnect (worker will post the state change)
            break;
        case ID_SEND:
            SendMessageNow();
            SetFocus(hInput);
            break;
        }
        return 0;

    case WM_DRAWITEM:
        DrawButton((DRAWITEMSTRUCT*)lp);
        return TRUE;

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        HWND ctl = (HWND)lp;
        if (ctl == hStatus) {
            COLORREF c = (g_state == 0) ? C_MUTED : (g_state == 1 ? C_AMBER : RGB(67, 200, 130));
            SetTextColor(dc, c);
            SetBkColor(dc, C_BG);
            return (LRESULT)brBg;
        }
        SetTextColor(dc, C_TEXT);
        SetBkColor(dc, C_PANEL);
        return (LRESULT)brPanel;
    }

    case WM_APP_MSG: {
        auto* text = (std::wstring*)lp;
        AppendChat(Stamp() + L"Server: " + *text + L"\r\n");
        delete text;
        return 0;
    }

    case WM_APP_STATE:
        if (wp == 1) {
            g_state = 2;
            AppendSystem(L"Connected successfully!");
        } else {
            g_state = 0;
            AppendSystem(lp == 1 ? L"Connection failed!" : L"Disconnected.");
        }
        UpdateUi();
        return 0;

    case WM_CLOSE:
        CloseSock();
        if (g_worker.joinable()) g_worker.join();
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        DeleteObject(brBg);
        DeleteObject(brPanel);
        DeleteObject(fontUi);
        DeleteObject(fontChat);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------- Entry point ----------------
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nShow)
{
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        MessageBoxW(nullptr, L"Winsock initialization failed!", L"Error", MB_ICONERROR);
        return 1;
    }

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(C_BG);
    wc.lpszClassName = L"ChatClientWnd";
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"TCP Chat Client",
                                WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 560, 640,
                                nullptr, nullptr, hInst, nullptr);
    ShowWindow(hwnd, nShow);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    WSACleanup();
    return (int)msg.wParam;
}
