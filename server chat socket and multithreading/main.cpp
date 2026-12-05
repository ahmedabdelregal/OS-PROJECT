// ============================================================
//  TCP Chat Server - Win32 GUI (dark theme)
//
//  Build (MinGW / Code::Blocks):
//    Compiler options : -DUNICODE -D_UNICODE
//    Linker options   : -municode -mwindows -static -lws2_32 -lcomctl32 -lgdi32 -luxtheme
//
//  Build (MSVC):
//    cl /EHsc /DUNICODE /D_UNICODE chat_server_gui.cpp /link /SUBSYSTEM:WINDOWS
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

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "Ws2_32.lib")
#pragma comment(lib, "Comctl32.lib")
#pragma comment(lib, "Gdi32.lib")
#pragma comment(lib, "Uxtheme.lib")
#endif

// ---------------- IDs & messages ----------------
enum { ID_PORT = 101, ID_START, ID_STATUS, ID_LOG, ID_INPUT, ID_SEND };
// wParam = new client count (or -1 for "no change"), lParam = std::wstring*
const UINT WM_APP_LOG = WM_APP + 1;

// ---------------- Colors ----------------
const COLORREF C_BG      = RGB(24, 26, 32);
const COLORREF C_PANEL   = RGB(33, 36, 46);
const COLORREF C_TEXT    = RGB(230, 233, 240);
const COLORREF C_MUTED   = RGB(140, 146, 160);
const COLORREF C_ACCENT  = RGB(88, 101, 242);
const COLORREF C_GREEN   = RGB(46, 160, 100);
const COLORREF C_RED     = RGB(215, 65, 70);
const COLORREF C_DISABLE = RGB(58, 62, 74);

// ---------------- Globals ----------------
HWND hMain, hPort, hStart, hStatus, hLog, hInput, hSend;
HBRUSH brBg, brPanel;
HFONT fontUi, fontLog;

std::vector<SOCKET> clients;
std::mutex clientsMutex;
std::atomic<SOCKET> g_listen(INVALID_SOCKET);
std::atomic<int> g_active(0);  // running client threads
std::thread g_acceptThread;

bool g_running = false;  // UI thread only
int g_port = 0;
int g_clientCount = 0;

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

void AppendLog(const std::wstring& text)
{
    int len = GetWindowTextLengthW(hLog);
    SendMessageW(hLog, EM_SETSEL, len, len);
    SendMessageW(hLog, EM_REPLACESEL, FALSE, (LPARAM)text.c_str());
    SendMessageW(hLog, WM_VSCROLL, SB_BOTTOM, 0);
}

void AppendSystem(const std::wstring& text)
{
    AppendLog(Stamp() + L"• " + text + L"\r\n");
}

// Thread-safe: called from worker threads, handled on the UI thread
void PostLog(const std::wstring& line, int clientCount = -1)
{
    auto* p = new std::wstring(line);
    if (!PostMessageW(hMain, WM_APP_LOG, (WPARAM)clientCount, (LPARAM)p))
        delete p;
}

int ClientCount()
{
    std::lock_guard<std::mutex> lock(clientsMutex);
    return (int)clients.size();
}

// ---------------- Networking ----------------
void Broadcast(const std::string& message, SOCKET sender)
{
    std::lock_guard<std::mutex> lock(clientsMutex);
    for (SOCKET c : clients) {
        if (c != sender)
            send(c, message.c_str(), (int)message.length(), 0);
    }
}

void HandleClient(SOCKET sock, std::string ip)
{
    char buffer[2048];

    while (true) {
        int n = recv(sock, buffer, sizeof(buffer), 0);
        if (n <= 0) break;

        std::string text(buffer, n);
        PostLog(Stamp() + Utf8ToWide(ip) + L": " + Utf8ToWide(text) + L"\r\n");
        Broadcast("Client (" + ip + "): " + text, sock);
    }

    int count;
    {
        std::lock_guard<std::mutex> lock(clientsMutex);
        clients.erase(std::remove(clients.begin(), clients.end(), sock), clients.end());
        count = (int)clients.size();
    }
    closesocket(sock);

    PostLog(Stamp() + L"• Client disconnected: " + Utf8ToWide(ip) + L"\r\n", count);
    g_active--;
}

void AcceptLoop(SOCKET listenSock)
{
    while (true) {
        sockaddr_in ca{};
        int len = sizeof(ca);
        SOCKET c = accept(listenSock, (sockaddr*)&ca, &len);

        if (c == INVALID_SOCKET) {
            if (g_listen.load() != listenSock) break;  // server was stopped
            continue;
        }

        char ipbuf[INET_ADDRSTRLEN] = "?";
        inet_ntop(AF_INET, &ca.sin_addr, ipbuf, sizeof(ipbuf));

        int count;
        {
            std::lock_guard<std::mutex> lock(clientsMutex);
            clients.push_back(c);
            count = (int)clients.size();
        }

        g_active++;
        std::thread(HandleClient, c, std::string(ipbuf)).detach();
        PostLog(Stamp() + L"• Client connected: " + Utf8ToWide(ipbuf) + L"\r\n", count);
    }
}

// ---------------- UI logic ----------------
void UpdateUi()
{
    SetWindowTextW(hStart, g_running ? L"Stop" : L"Start");

    if (g_running)
        SetWindowTextW(hStatus, (L"●  Running on port " + std::to_wstring(g_port) +
                                 L"   |   Clients: " + std::to_wstring(g_clientCount)).c_str());
    else
        SetWindowTextW(hStatus, L"●  Stopped");

    EnableWindow(hPort, !g_running);
    EnableWindow(hInput, g_running);
    EnableWindow(hSend, g_running);

    InvalidateRect(hStart, nullptr, TRUE);
    InvalidateRect(hSend, nullptr, TRUE);
    InvalidateRect(hStatus, nullptr, TRUE);
}

void StartServer()
{
    int port = _wtoi(GetText(hPort).c_str());
    if (port <= 0 || port > 65535) {
        AppendSystem(L"Invalid port.");
        return;
    }

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        AppendSystem(L"Socket creation failed!");
        return;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)port);
    addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(s, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        AppendSystem(L"Bind failed! Port may already be in use.");
        closesocket(s);
        return;
    }

    if (listen(s, SOMAXCONN) == SOCKET_ERROR) {
        AppendSystem(L"Listen failed!");
        closesocket(s);
        return;
    }

    g_listen = s;
    g_port = port;
    g_running = true;
    g_clientCount = 0;
    g_acceptThread = std::thread(AcceptLoop, s);

    UpdateUi();
    AppendSystem(L"Server started on port " + std::to_wstring(port) + L".");
}

void StopServer()
{
    if (!g_running) return;

    // 1) stop accepting
    SOCKET s = g_listen.exchange(INVALID_SOCKET);
    if (s != INVALID_SOCKET) {
        shutdown(s, SD_BOTH);
        closesocket(s);
    }
    if (g_acceptThread.joinable()) g_acceptThread.join();

    // 2) kick all clients (their threads close the sockets)
    {
        std::lock_guard<std::mutex> lock(clientsMutex);
        for (SOCKET c : clients) shutdown(c, SD_BOTH);
    }

    // 3) wait for client threads to finish (max ~3s)
    for (int i = 0; i < 300 && g_active.load() > 0; i++) Sleep(10);

    g_running = false;
    g_clientCount = 0;
    UpdateUi();
    AppendSystem(L"Server stopped.");
}

void SendFromServer()
{
    if (!g_running) return;

    std::wstring text = GetText(hInput);
    if (text.empty()) return;

    Broadcast(WideToUtf8(text), INVALID_SOCKET);  // to everyone
    AppendLog(Stamp() + L"You (server): " + text + L"\r\n");
    SetWindowTextW(hInput, L"");
}

LRESULT CALLBACK InputProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR)
{
    if (m == WM_CHAR && w == VK_RETURN) {
        SendFromServer();
        return 0;
    }
    return DefSubclassProc(h, m, w, l);
}

void DrawButton(DRAWITEMSTRUCT* d)
{
    bool disabled = (d->itemState & ODS_DISABLED) != 0;
    bool pressed  = (d->itemState & ODS_SELECTED) != 0;

    COLORREF base;
    if (d->CtlID == ID_START) base = g_running ? C_RED : C_GREEN;
    else                      base = C_ACCENT;

    if (disabled)     base = C_DISABLE;
    else if (pressed) base = RGB(GetRValue(base) * 3 / 4, GetGValue(base) * 3 / 4, GetBValue(base) * 3 / 4);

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

    MoveWindow(hPort, m, m, 90, h, TRUE);
    MoveWindow(hStart, m + 98, m, 120, h, TRUE);
    MoveWindow(hStatus, m, m + h + 8, W - 2 * m, 22, TRUE);

    int top = m + h + 8 + 22 + 8;
    int inputY = H - m - h;
    MoveWindow(hLog, m, top, W - 2 * m, inputY - top - 8, TRUE);
    MoveWindow(hInput, m, inputY, W - 2 * m - 112, h, TRUE);
    MoveWindow(hSend, W - m - 104, inputY, 104, h, TRUE);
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
        fontLog = CreateFontW(-18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

        HINSTANCE hi = GetModuleHandleW(nullptr);

        hPort = CreateWindowExW(0, L"EDIT", L"8080", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL | ES_NUMBER,
                                0, 0, 0, 0, hwnd, (HMENU)ID_PORT, hi, nullptr);
        hStart = CreateWindowExW(0, L"BUTTON", L"Start", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                 0, 0, 0, 0, hwnd, (HMENU)ID_START, hi, nullptr);
        hStatus = CreateWindowExW(0, L"STATIC", L"●  Stopped", WS_CHILD | WS_VISIBLE,
                                  0, 0, 0, 0, hwnd, (HMENU)ID_STATUS, hi, nullptr);
        hLog = CreateWindowExW(0, L"EDIT", L"",
                               WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
                               0, 0, 0, 0, hwnd, (HMENU)ID_LOG, hi, nullptr);
        hInput = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                                 0, 0, 0, 0, hwnd, (HMENU)ID_INPUT, hi, nullptr);
        hSend = CreateWindowExW(0, L"BUTTON", L"Broadcast", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                0, 0, 0, 0, hwnd, (HMENU)ID_SEND, hi, nullptr);

        for (HWND c : {hPort, hStart, hStatus, hInput, hSend})
            SendMessageW(c, WM_SETFONT, (WPARAM)fontUi, TRUE);
        SendMessageW(hLog, WM_SETFONT, (WPARAM)fontLog, TRUE);

        SendMessageW(hLog, EM_LIMITTEXT, 0, 0);
        SendMessageW(hLog, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(10, 10));
        SetWindowTheme(hLog, L"DarkMode_Explorer", nullptr);
        SetWindowSubclass(hInput, InputProc, 1, 0);

        UpdateUi();
        AppendSystem(L"Choose a port and press Start.");
        return 0;
    }

    case WM_SIZE:
        Layout();
        return 0;

    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = 460;
        mm->ptMinTrackSize.y = 380;
        return 0;
    }

    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_START:
            if (g_running) StopServer();
            else StartServer();
            break;
        case ID_SEND:
            SendFromServer();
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
            SetTextColor(dc, g_running ? RGB(67, 200, 130) : C_MUTED);
            SetBkColor(dc, C_BG);
            return (LRESULT)brBg;
        }
        SetTextColor(dc, C_TEXT);
        SetBkColor(dc, C_PANEL);
        return (LRESULT)brPanel;
    }

    case WM_APP_LOG: {
        auto* line = (std::wstring*)lp;
        if (g_running) {
            int c = (int)wp;
            if (c >= 0) {
                g_clientCount = c;
                UpdateUi();
            }
        }
        AppendLog(*line);
        delete line;
        return 0;
    }

    case WM_CLOSE:
        StopServer();
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        DeleteObject(brBg);
        DeleteObject(brPanel);
        DeleteObject(fontUi);
        DeleteObject(fontLog);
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
    wc.lpszClassName = L"ChatServerWnd";
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"TCP Chat Server",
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
