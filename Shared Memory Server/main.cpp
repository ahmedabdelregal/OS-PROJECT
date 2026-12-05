
#include <windows.h>
#include <string>
#include <thread>
#include <atomic>
#include <vector>
#include <algorithm>
#include <cstring>
#include <climits>

using namespace std;

// =====================================================
// Shared Memory Structure - MUST MATCH CLIENT
// =====================================================

struct SharedData
{
    char clientToServer[1024];
    char serverToClient[1024];
};

// =====================================================
// Shared Memory and Semaphore Names
// =====================================================

const wchar_t* MEMORY_NAME = L"Local\\SharedChatMemory";

const wchar_t* C2S_EMPTY = L"Local\\Chat_C2S_Empty";
const wchar_t* C2S_FULL  = L"Local\\Chat_C2S_Full";

const wchar_t* S2C_EMPTY = L"Local\\Chat_S2C_Empty";
const wchar_t* S2C_FULL  = L"Local\\Chat_S2C_Full";

// =====================================================
// Global Variables
// =====================================================

atomic<bool> running(false);

HANDLE hMemory = NULL;
HANDLE hC2SEmpty = NULL;
HANDLE hC2SFull = NULL;
HANDLE hS2CEmpty = NULL;
HANDLE hS2CFull = NULL;

SharedData* sharedData = nullptr;

thread receiverThread;

HWND mainWindow = NULL;
HWND chatBox = NULL;
HWND messageInput = NULL;
HWND sendButton = NULL;
HWND disconnectButton = NULL;
HWND statusLabel = NULL;

HFONT mainFont = NULL;
HFONT titleFont = NULL;

HBRUSH backgroundBrush = NULL;
HBRUSH panelBrush = NULL;
HBRUSH inputBrush = NULL;

const UINT WM_NEW_MESSAGE = WM_APP + 1;
const UINT WM_CLIENT_DISCONNECTED = WM_APP + 2;

#define ID_INPUT       1001
#define ID_SEND        1002
#define ID_DISCONNECT  1003

const wchar_t* CHAT_CLASS = L"SharedMemoryChatView";

// =====================================================
// Colors
// =====================================================

const COLORREF BG_COLOR     = RGB(15, 23, 42);
const COLORREF PANEL_COLOR  = RGB(30, 41, 59);
const COLORREF ACCENT_COLOR = RGB(16, 185, 129);
const COLORREF TEXT_COLOR   = RGB(241, 245, 249);
const COLORREF MUTED_COLOR  = RGB(148, 163, 184);
const COLORREF INPUT_COLOR  = RGB(51, 65, 85);
const COLORREF BLUE_COLOR   = RGB(37, 99, 235);

// =====================================================
// Chat Message Structure
// =====================================================

struct ChatMessage
{
    wstring sender;
    wstring text;

    // 0 = Client
    // 1 = You
    // 2 = System
    int type;
};

vector<ChatMessage> chatMessages;

int chatScrollPosition = 0;

// =====================================================
// UTF-8 / Unicode Conversion
// =====================================================

wstring UTF8ToWide(const string& text)
{
    if (text.empty())
        return L"";

    int size = MultiByteToWideChar(
        CP_UTF8,
        0,
        text.c_str(),
        -1,
        NULL,
        0
    );

    if (size <= 0)
        return L"";

    vector<wchar_t> buffer(size);

    MultiByteToWideChar(
        CP_UTF8,
        0,
        text.c_str(),
        -1,
        buffer.data(),
        size
    );

    return wstring(buffer.data());
}

string WideToUTF8(const wstring& text)
{
    if (text.empty())
        return "";

    int size = WideCharToMultiByte(
        CP_UTF8,
        0,
        text.c_str(),
        -1,
        NULL,
        0,
        NULL,
        NULL
    );

    if (size <= 0)
        return "";

    vector<char> buffer(size);

    WideCharToMultiByte(
        CP_UTF8,
        0,
        text.c_str(),
        -1,
        buffer.data(),
        size,
        NULL,
        NULL
    );

    return string(buffer.data());
}

// =====================================================
// Calculate Chat Content Height
// =====================================================

int GetChatContentHeight(HDC hdc, int width)
{
    int totalHeight = 15;

    int maxBubbleWidth = max(190, width * 65 / 100);

    HFONT oldFont = (HFONT)SelectObject(
        hdc,
        mainFont
    );

    for (const auto& msg : chatMessages)
    {
        if (msg.type == 2)
        {
            totalHeight += 45;
            continue;
        }

        RECT textRect = {
            0,
            0,
            maxBubbleWidth - 25,
            0
        };

        DrawTextW(
            hdc,
            msg.text.c_str(),
            -1,
            &textRect,
            DT_CALCRECT |
            DT_WORDBREAK |
            DT_NOPREFIX |
            DT_RTLREADING
        );

        int textHeight =
            textRect.bottom - textRect.top;

        totalHeight += textHeight + 61;
    }

    SelectObject(hdc, oldFont);

    return totalHeight + 15;
}

// =====================================================
// Append Chat Message
// =====================================================

void AppendChat(
    const wstring& sender,
    const wstring& message)
{
    if (!chatBox)
        return;

    ChatMessage msg;

    msg.sender = sender;
    msg.text = message;

    if (sender == L"[Client] ")
        msg.type = 0;
    else if (sender == L"[You] ")
        msg.type = 1;
    else
        msg.type = 2;

    chatMessages.push_back(msg);

    // Automatically scroll to latest message
    chatScrollPosition = INT_MAX;

    InvalidateRect(chatBox, NULL, TRUE);
}

// =====================================================
// Custom Chat Window Procedure
// =====================================================

LRESULT CALLBACK ChatWindowProcedure(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    switch (message)
    {
        case WM_ERASEBKGND:
        {
            return 1;
        }

        case WM_PAINT:
        {
            PAINTSTRUCT ps;

            HDC hdc = BeginPaint(hwnd, &ps);

            RECT clientRect;

            GetClientRect(hwnd, &clientRect);

            int width = clientRect.right;
            int height = clientRect.bottom;

            // Background
            HBRUSH bgBrush = CreateSolidBrush(BG_COLOR);

            FillRect(
                hdc,
                &clientRect,
                bgBrush
            );

            DeleteObject(bgBrush);

            // Calculate scrolling
            int contentHeight = GetChatContentHeight(
                hdc,
                width
            );

            int maxScroll = max(
                0,
                contentHeight - height
            );

            chatScrollPosition = min(
                chatScrollPosition,
                maxScroll
            );

            SCROLLINFO si = {};

            si.cbSize = sizeof(si);

            si.fMask =
                SIF_RANGE |
                SIF_PAGE |
                SIF_POS;

            si.nMin = 0;
            si.nMax = contentHeight;
            si.nPage = height;
            si.nPos = chatScrollPosition;

            SetScrollInfo(
                hwnd,
                SB_VERT,
                &si,
                TRUE
            );

            int y = 15 - chatScrollPosition;

            int maxBubbleWidth = max(
                190,
                width * 65 / 100
            );

            HFONT oldFont = (HFONT)SelectObject(
                hdc,
                mainFont
            );

            SetBkMode(hdc, TRANSPARENT);

            // Draw every message
            for (const auto& msg : chatMessages)
            {
                // =====================================
                // SYSTEM MESSAGE
                // =====================================

                if (msg.type == 2)
                {
                    RECT systemRect = {
                        10,
                        y,
                        width - 10,
                        y + 40
                    };

                    SetTextColor(
                        hdc,
                        MUTED_COLOR
                    );

                    DrawTextW(
                        hdc,
                        msg.text.c_str(),
                        -1,
                        &systemRect,
                        DT_CENTER |
                        DT_VCENTER |
                        DT_SINGLELINE |
                        DT_NOPREFIX
                    );

                    y += 45;

                    continue;
                }

                // =====================================
                // CALCULATE MESSAGE SIZE
                // =====================================

                RECT textRect = {
                    0,
                    0,
                    maxBubbleWidth - 25,
                    0
                };

                DrawTextW(
                    hdc,
                    msg.text.c_str(),
                    -1,
                    &textRect,
                    DT_CALCRECT |
                    DT_WORDBREAK |
                    DT_NOPREFIX |
                    DT_RTLREADING
                );

                int textWidth =
                    textRect.right - textRect.left;

                int textHeight =
                    textRect.bottom - textRect.top;

                int bubbleWidth = min(
                    maxBubbleWidth,
                    max(190, textWidth + 25)
                );

                int bubbleHeight = textHeight + 43;

                // =====================================
                // MESSAGE POSITION
                // =====================================

                int x;

                if (msg.type == 1)
                {
                    // Server messages on RIGHT
                    x = width - bubbleWidth - 20;
                }
                else
                {
                    // Client messages on LEFT
                    x = 20;
                }

                RECT bubbleRect = {
                    x,
                    y,
                    x + bubbleWidth,
                    y + bubbleHeight
                };

                // =====================================
                // DRAW BUBBLE
                // =====================================

                COLORREF bubbleColor =
                    (msg.type == 1)
                    ? BLUE_COLOR
                    : PANEL_COLOR;

                HBRUSH bubbleBrush = CreateSolidBrush(
                    bubbleColor
                );

                HGDIOBJ oldBrush = SelectObject(
                    hdc,
                    bubbleBrush
                );

                HGDIOBJ oldPen = SelectObject(
                    hdc,
                    GetStockObject(NULL_PEN)
                );

                RoundRect(
                    hdc,
                    bubbleRect.left,
                    bubbleRect.top,
                    bubbleRect.right,
                    bubbleRect.bottom,
                    18,
                    18
                );

                SelectObject(hdc, oldBrush);
                SelectObject(hdc, oldPen);

                DeleteObject(bubbleBrush);

                // =====================================
                // SENDER NAME
                // =====================================

                RECT senderRect = {
                    x + 13,
                    y + 7,
                    x + bubbleWidth - 12,
                    y + 25
                };

                SetTextColor(
                    hdc,
                    msg.type == 1
                    ? RGB(191, 219, 254)
                    : ACCENT_COLOR
                );

                DrawTextW(
                    hdc,
                    msg.sender.c_str(),
                    -1,
                    &senderRect,
                    DT_SINGLELINE |
                    DT_VCENTER |
                    DT_NOPREFIX
                );

                // =====================================
                // MESSAGE TEXT
                // =====================================

                RECT bodyRect = {
                    x + 13,
                    y + 27,
                    x + bubbleWidth - 12,
                    y + bubbleHeight - 7
                };

                SetTextColor(
                    hdc,
                    TEXT_COLOR
                );

                DrawTextW(
                    hdc,
                    msg.text.c_str(),
                    -1,
                    &bodyRect,
                    DT_WORDBREAK |
                    DT_NOPREFIX |
                    DT_RTLREADING
                );

                y += bubbleHeight + 18;
            }

            SelectObject(hdc, oldFont);

            EndPaint(hwnd, &ps);

            return 0;
        }

        // =============================================
        // VERTICAL SCROLL
        // =============================================

        case WM_VSCROLL:
        {
            SCROLLINFO si = {};

            si.cbSize = sizeof(si);
            si.fMask = SIF_ALL;

            GetScrollInfo(
                hwnd,
                SB_VERT,
                &si
            );

            int oldPosition = chatScrollPosition;

            switch (LOWORD(wParam))
            {
                case SB_LINEUP:
                    chatScrollPosition -= 30;
                    break;

                case SB_LINEDOWN:
                    chatScrollPosition += 30;
                    break;

                case SB_PAGEUP:
                    chatScrollPosition -= si.nPage;
                    break;

                case SB_PAGEDOWN:
                    chatScrollPosition += si.nPage;
                    break;

                case SB_THUMBTRACK:
                    chatScrollPosition = si.nTrackPos;
                    break;

                case SB_THUMBPOSITION:
                    chatScrollPosition = si.nTrackPos;
                    break;

                case SB_TOP:
                    chatScrollPosition = 0;
                    break;

                case SB_BOTTOM:
                    chatScrollPosition = max(
                        0,
                        si.nMax - (int)si.nPage + 1
                    );
                    break;
            }

            int maxScroll = max(
                0,
                si.nMax - (int)si.nPage + 1
            );

            chatScrollPosition = max(
                0,
                min(chatScrollPosition, maxScroll)
            );

            if (oldPosition != chatScrollPosition)
            {
                InvalidateRect(
                    hwnd,
                    NULL,
                    TRUE
                );
            }

            return 0;
        }

        // =============================================
        // MOUSE WHEEL
        // =============================================

        case WM_MOUSEWHEEL:
        {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);

            SendMessageW(
                hwnd,
                WM_VSCROLL,
                delta > 0
                    ? SB_LINEUP
                    : SB_LINEDOWN,
                0
            );

            return 0;
        }
    }

    return DefWindowProcW(
        hwnd,
        message,
        wParam,
        lParam
    );
}

// =====================================================
// Send Message To Client
// =====================================================

void SendMessageToClient()
{
    if (!running || !sharedData)
        return;

    int length = GetWindowTextLengthW(
        messageInput
    );

    if (length <= 0)
        return;

    vector<wchar_t> buffer(length + 1);

    GetWindowTextW(
        messageInput,
        buffer.data(),
        length + 1
    );

    wstring wideMessage(buffer.data());

    if (wideMessage.empty())
        return;

    string message = WideToUTF8(
        wideMessage
    );

    // Maximum buffer = 1023 bytes
    if (message.size() > 1023)
    {
        message.resize(1023);

        // Remove incomplete UTF-8 characters
        while (!message.empty())
        {
            int result = MultiByteToWideChar(
                CP_UTF8,
                MB_ERR_INVALID_CHARS,
                message.data(),
                (int)message.size(),
                NULL,
                0
            );

            if (result > 0)
                break;

            message.pop_back();
        }
    }

    DWORD result = WaitForSingleObject(
        hS2CEmpty,
        0
    );

    if (result != WAIT_OBJECT_0)
    {
        MessageBoxW(
            mainWindow,
            L"Please wait. The previous message has not been received yet.",
            L"Message Pending",
            MB_OK | MB_ICONINFORMATION
        );

        return;
    }

    ZeroMemory(
        sharedData->serverToClient,
        sizeof(sharedData->serverToClient)
    );

    memcpy(
        sharedData->serverToClient,
        message.c_str(),
        message.size()
    );

    sharedData->serverToClient[message.size()] = '\0';

    ReleaseSemaphore(
        hS2CFull,
        1,
        NULL
    );

    AppendChat(
        L"[You] ",
        wideMessage
    );

    SetWindowTextW(
        messageInput,
        L""
    );
}

// =====================================================
// Receive Messages From Client
// =====================================================

void ReceiveMessages()
{
    while (running)
    {
        DWORD result = WaitForSingleObject(
            hC2SFull,
            500
        );

        if (!running)
            break;

        if (result == WAIT_OBJECT_0)
        {
            string message = sharedData->clientToServer;

            // Release buffer
            ReleaseSemaphore(
                hC2SEmpty,
                1,
                NULL
            );

            if (message == "/exit")
            {
                PostMessageW(
                    mainWindow,
                    WM_CLIENT_DISCONNECTED,
                    0,
                    0
                );

                continue;
            }

            wstring wideMessage = UTF8ToWide(
                message
            );

            wstring* receivedMessage =
                new wstring(wideMessage);

            if (!PostMessageW(
                mainWindow,
                WM_NEW_MESSAGE,
                0,
                (LPARAM)receivedMessage))
            {
                delete receivedMessage;
            }
        }
        else if (result == WAIT_FAILED)
        {
            break;
        }
    }
}

// =====================================================
// Create GUI Controls
// =====================================================

void CreateControls(HWND hwnd)
{
    // Main Font
    mainFont = CreateFontW(
        18, 0, 0, 0,
        FW_NORMAL,
        FALSE, FALSE, FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY,
        DEFAULT_PITCH,
        L"Segoe UI"
    );

    // Title Font
    titleFont = CreateFontW(
        27, 0, 0, 0,
        FW_BOLD,
        FALSE, FALSE, FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY,
        DEFAULT_PITCH,
        L"Segoe UI"
    );

    // =============================================
    // HEADER TITLE
    // =============================================

    HWND title = CreateWindowExW(
        0,
        L"STATIC",
        L"SHARED MEMORY CHAT",
        WS_CHILD | WS_VISIBLE,
        25, 20, 420, 40,
        hwnd,
        NULL,
        NULL,
        NULL
    );

    SendMessageW(
        title,
        WM_SETFONT,
        (WPARAM)titleFont,
        TRUE
    );

    // =============================================
    // SUBTITLE
    // =============================================

    HWND subtitle = CreateWindowExW(
        0,
        L"STATIC",
        L"SERVER CONTROL PANEL",
        WS_CHILD | WS_VISIBLE,
        28, 62, 300, 25,
        hwnd,
        NULL,
        NULL,
        NULL
    );

    SendMessageW(
        subtitle,
        WM_SETFONT,
        (WPARAM)mainFont,
        TRUE
    );

    // =============================================
    // STATUS
    // =============================================

    statusLabel = CreateWindowExW(
        0,
        L"STATIC",
        L"\x25CF Server Running - Waiting for Client",
        WS_CHILD | WS_VISIBLE,
        25, 105, 650, 30,
        hwnd,
        NULL,
        NULL,
        NULL
    );

    SendMessageW(
        statusLabel,
        WM_SETFONT,
        (WPARAM)mainFont,
        TRUE
    );

    // =============================================
    // CUSTOM CHAT VIEW
    // =============================================

    chatBox = CreateWindowExW(
        WS_EX_CLIENTEDGE,
        CHAT_CLASS,
        L"",
        WS_CHILD |
        WS_VISIBLE |
        WS_VSCROLL |
        WS_CLIPCHILDREN,
        25, 150, 750, 360,
        hwnd,
        NULL,
        NULL,
        NULL
    );

    // =============================================
    // MESSAGE INPUT
    // =============================================

    messageInput = CreateWindowExW(
        WS_EX_RTLREADING,
        L"EDIT",
        L"",
        WS_CHILD |
        WS_VISIBLE |
        WS_BORDER |
        ES_AUTOHSCROLL,
        25, 535, 520, 42,
        hwnd,
        (HMENU)ID_INPUT,
        NULL,
        NULL
    );

    SendMessageW(
        messageInput,
        WM_SETFONT,
        (WPARAM)mainFont,
        TRUE
    );

    // =============================================
    // SEND BUTTON
    // =============================================

    sendButton = CreateWindowExW(
        0,
        L"BUTTON",
        L"Send",
        WS_CHILD |
        WS_VISIBLE |
        BS_PUSHBUTTON,
        565, 535, 95, 42,
        hwnd,
        (HMENU)ID_SEND,
        NULL,
        NULL
    );

    SendMessageW(
        sendButton,
        WM_SETFONT,
        (WPARAM)mainFont,
        TRUE
    );

    // =============================================
    // DISCONNECT BUTTON
    // =============================================

    disconnectButton = CreateWindowExW(
        0,
        L"BUTTON",
        L"Disconnect",
        WS_CHILD |
        WS_VISIBLE |
        BS_PUSHBUTTON,
        675, 535, 100, 42,
        hwnd,
        (HMENU)ID_DISCONNECT,
        NULL,
        NULL
    );

    SendMessageW(
        disconnectButton,
        WM_SETFONT,
        (WPARAM)mainFont,
        TRUE
    );

    // =============================================
    // FOOTER
    // =============================================

    HWND footer = CreateWindowExW(
        0,
        L"STATIC",
        L"Shared Memory  |  Semaphores  |  Multithreading",
        WS_CHILD | WS_VISIBLE,
        25, 595, 650, 25,
        hwnd,
        NULL,
        NULL,
        NULL
    );

    SendMessageW(
        footer,
        WM_SETFONT,
        (WPARAM)mainFont,
        TRUE
    );
}

// =====================================================
// Initialize Shared Memory And Semaphores
// =====================================================

bool InitializeServer()
{
    // Shared Memory
    hMemory = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        NULL,
        PAGE_READWRITE,
        0,
        sizeof(SharedData),
        MEMORY_NAME
    );

    if (!hMemory)
        return false;

    sharedData = (SharedData*)MapViewOfFile(
        hMemory,
        FILE_MAP_ALL_ACCESS,
        0,
        0,
        sizeof(SharedData)
    );

    if (!sharedData)
        return false;

    ZeroMemory(
        sharedData,
        sizeof(SharedData)
    );

    // Semaphores
    hC2SEmpty = CreateSemaphoreW(
        NULL, 1, 1, C2S_EMPTY
    );

    hC2SFull = CreateSemaphoreW(
        NULL, 0, 1, C2S_FULL
    );

    hS2CEmpty = CreateSemaphoreW(
        NULL, 1, 1, S2C_EMPTY
    );

    hS2CFull = CreateSemaphoreW(
        NULL, 0, 1, S2C_FULL
    );

    if (!hC2SEmpty ||
        !hC2SFull ||
        !hS2CEmpty ||
        !hS2CFull)
    {
        return false;
    }

    running = true;

    return true;
}

// =====================================================
// Cleanup
// =====================================================

void CleanupServer()
{
    running = false;

    if (hC2SFull)
    {
        ReleaseSemaphore(
            hC2SFull,
            1,
            NULL
        );
    }

    if (receiverThread.joinable())
        receiverThread.join();

    if (sharedData)
    {
        UnmapViewOfFile(sharedData);
        sharedData = nullptr;
    }

    if (hMemory)
    {
        CloseHandle(hMemory);
        hMemory = NULL;
    }

    if (hC2SEmpty)
        CloseHandle(hC2SEmpty);

    if (hC2SFull)
        CloseHandle(hC2SFull);

    if (hS2CEmpty)
        CloseHandle(hS2CEmpty);

    if (hS2CFull)
        CloseHandle(hS2CFull);

    hC2SEmpty = NULL;
    hC2SFull = NULL;
    hS2CEmpty = NULL;
    hS2CFull = NULL;
}

// =====================================================
// Main Window Procedure
// =====================================================

LRESULT CALLBACK WindowProcedure(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    switch (message)
    {
        // =============================================
        // CREATE
        // =============================================

        case WM_CREATE:
        {
            CreateControls(hwnd);

            receiverThread = thread(
                ReceiveMessages
            );

            AppendChat(
                L"[System] ",
                L"Server started successfully."
            );

            AppendChat(
                L"[System] ",
                L"Waiting for client connection..."
            );

            return 0;
        }

        // =============================================
        // COMMANDS
        // =============================================

        case WM_COMMAND:
        {
            switch (LOWORD(wParam))
            {
                case ID_SEND:
                {
                    if (HIWORD(wParam) == BN_CLICKED)
                    {
                        SendMessageToClient();
                    }

                    return 0;
                }

                case ID_DISCONNECT:
                {
                    if (running)
                    {
                        DWORD result = WaitForSingleObject(
                            hS2CEmpty,
                            0
                        );

                        if (result == WAIT_OBJECT_0)
                        {
                            const char* exitMessage = "/exit";

                            strcpy_s(
                                sharedData->serverToClient,
                                sizeof(sharedData->serverToClient),
                                exitMessage
                            );

                            ReleaseSemaphore(
                                hS2CFull,
                                1,
                                NULL
                            );
                        }

                        running = false;

                        EnableWindow(
                            sendButton,
                            FALSE
                        );

                        EnableWindow(
                            messageInput,
                            FALSE
                        );

                        EnableWindow(
                            disconnectButton,
                            FALSE
                        );

                        SetWindowTextW(
                            statusLabel,
                            L"\x25CF Server Disconnected"
                        );

                        AppendChat(
                            L"[System] ",
                            L"Server disconnected."
                        );
                    }

                    return 0;
                }
            }

            break;
        }

        // =============================================
        // NEW MESSAGE FROM CLIENT
        // =============================================

        case WM_NEW_MESSAGE:
        {
            wstring* messageText =
                (wstring*)lParam;

            if (messageText)
            {
                AppendChat(
                    L"[Client] ",
                    *messageText
                );

                delete messageText;
            }

            return 0;
        }

        // =============================================
        // CLIENT DISCONNECTED
        // =============================================

        case WM_CLIENT_DISCONNECTED:
        {
            AppendChat(
                L"[System] ",
                L"Client requested to disconnect."
            );

            SetWindowTextW(
                statusLabel,
                L"\x25CF Client Disconnected"
            );

            return 0;
        }

        // =============================================
        // STATIC COLORS
        // =============================================

        case WM_CTLCOLORSTATIC:
        {
            HDC hdc = (HDC)wParam;

            SetBkMode(
                hdc,
                TRANSPARENT
            );

            HWND control = (HWND)lParam;

            if (control == statusLabel)
            {
                SetTextColor(
                    hdc,
                    ACCENT_COLOR
                );
            }
            else
            {
                SetTextColor(
                    hdc,
                    TEXT_COLOR
                );
            }

            return (LRESULT)backgroundBrush;
        }

        // =============================================
        // EDIT COLORS
        // =============================================

        case WM_CTLCOLOREDIT:
        {
            HDC hdc = (HDC)wParam;

            SetTextColor(
                hdc,
                TEXT_COLOR
            );

            SetBkColor(
                hdc,
                INPUT_COLOR
            );

            return (LRESULT)inputBrush;
        }

        // =============================================
        // RESIZE WINDOW
        // =============================================

        case WM_SIZE:
        {
            int width = LOWORD(lParam);
            int height = HIWORD(lParam);

            if (chatBox)
            {
                MoveWindow(
                    chatBox,
                    25,
                    150,
                    width - 50,
                    height - 275,
                    TRUE
                );

                MoveWindow(
                    messageInput,
                    25,
                    height - 100,
                    width - 280,
                    42,
                    TRUE
                );

                MoveWindow(
                    sendButton,
                    width - 235,
                    height - 100,
                    95,
                    42,
                    TRUE
                );

                MoveWindow(
                    disconnectButton,
                    width - 125,
                    height - 100,
                    100,
                    42,
                    TRUE
                );

                HWND footer = FindWindowExW(
                    hwnd,
                    NULL,
                    L"STATIC",
                    L"Shared Memory  |  Semaphores  |  Multithreading"
                );

                if (footer)
                {
                    MoveWindow(
                        footer,
                        25,
                        height - 45,
                        650,
                        25,
                        TRUE
                    );
                }
            }

            return 0;
        }

        // =============================================
        // DESTROY
        // =============================================

        case WM_DESTROY:
        {
            CleanupServer();

            PostQuitMessage(0);

            return 0;
        }
    }

    return DefWindowProcW(
        hwnd,
        message,
        wParam,
        lParam
    );
}

// =====================================================
// WIN MAIN
// =====================================================

int WINAPI WinMain(
    HINSTANCE hInstance,
    HINSTANCE,
    LPSTR,
    int nCmdShow)
{
    // Brushes
    backgroundBrush = CreateSolidBrush(
        BG_COLOR
    );

    panelBrush = CreateSolidBrush(
        PANEL_COLOR
    );

    inputBrush = CreateSolidBrush(
        INPUT_COLOR
    );

    // Initialize Server
    if (!InitializeServer())
    {
        MessageBoxW(
            NULL,
            L"Failed to initialize Shared Memory or Semaphores.\n"
            L"Make sure no old server instance is running.",
            L"Server Error",
            MB_OK | MB_ICONERROR
        );

        CleanupServer();

        return 1;
    }

    // =============================================
    // REGISTER CHAT WINDOW CLASS
    // =============================================

    WNDCLASSW chatClass = {};

    chatClass.lpfnWndProc = ChatWindowProcedure;

    chatClass.hInstance = hInstance;

    chatClass.lpszClassName = CHAT_CLASS;

    chatClass.hCursor = LoadCursorW(
        NULL,
        MAKEINTRESOURCEW(32512)
    );

    chatClass.hbrBackground = backgroundBrush;

    if (!RegisterClassW(&chatClass))
    {
        CleanupServer();

        return 1;
    }

    // =============================================
    // REGISTER MAIN WINDOW CLASS
    // =============================================

    const wchar_t CLASS_NAME[] =
        L"SharedMemoryServerWindow";

    WNDCLASSW wc = {};

    wc.lpfnWndProc = WindowProcedure;

    wc.hInstance = hInstance;

    wc.lpszClassName = CLASS_NAME;

    wc.hCursor = LoadCursorW(
        NULL,
        MAKEINTRESOURCEW(32512)
    );

    wc.hbrBackground = backgroundBrush;

    if (!RegisterClassW(&wc))
    {
        CleanupServer();

        return 1;
    }

    // =============================================
    // CREATE MAIN WINDOW
    // =============================================

    mainWindow = CreateWindowExW(
        0,
        CLASS_NAME,
        L"Shared Memory Chat - Server",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        830,
        700,
        NULL,
        NULL,
        hInstance,
        NULL
    );

    if (!mainWindow)
    {
        CleanupServer();

        return 1;
    }

    ShowWindow(
        mainWindow,
        nCmdShow
    );

    UpdateWindow(mainWindow);

    // =============================================
    // MESSAGE LOOP
    // =============================================

    MSG msg = {};

    while (GetMessageW(
        &msg,
        NULL,
        0,
        0) > 0)
    {
        TranslateMessage(&msg);

        DispatchMessageW(&msg);
    }

    // =============================================
    // RELEASE RESOURCES
    // =============================================

    if (mainFont)
        DeleteObject(mainFont);

    if (titleFont)
        DeleteObject(titleFont);

    if (backgroundBrush)
        DeleteObject(backgroundBrush);

    if (panelBrush)
        DeleteObject(panelBrush);

    if (inputBrush)
        DeleteObject(inputBrush);

    return 0;
}
