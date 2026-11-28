// BloodLib - raw-TCP alert sender (original: source\AlertSender.cpp).
// Alerts are NOT mail: each record is a length-prefixed binary blob (REPORT_daemon.md 4.4).
// UNVERIFIED: host/port/prefix strings were never found in the supplied files; this installation
// has no alert destination configured, so sending stays disabled unless
// AlertSender::Open(ip, port) is called; the queue, record format and sender thread are alive.
#include "BloodLib.h"
#include "Daemon.h"

#pragma comment(lib, "ws2_32.lib")

SOURCE_FILE("AlertSender.cpp");

namespace blood {

namespace {
const int kMaxQueued = 1000;
const wchar_t* const kPrefix1 = L"ALERT";
const wchar_t* const kPrefix2 = L"RankingDaemon";

struct Record {
    Record* next;
    char* bytes;
    DWORD length;
    DWORD sent;
    Record() : next(NULL), bytes(NULL), length(0), sent(0) {}
    ~Record() { delete[] bytes; }
};

CRITICAL_SECTION g_lock;
bool g_lockReady = false;
HANDLE g_queueEvent = NULL;
HANDLE g_socketEvent = NULL;
HANDLE g_thread = NULL;
Record* g_head = NULL;
Record* g_tail = NULL;
int g_count = 0;
bool g_running = false;
bool g_destinationEnabled = false;
SOCKET g_socket = INVALID_SOCKET;
sockaddr_in g_address;
WSADATA g_wsa;

const wchar_t* BaseName(const wchar_t* file) {
    const wchar_t* base = file ? file : L"";
    for (const wchar_t* p = base; *p; ++p) if (*p == L'\\' || *p == L'/') base = p + 1;
    return base;
}

void Put16(char*& p, unsigned short v) { memcpy(p, &v, 2); p += 2; }
void Put32(char*& p, unsigned int v) { memcpy(p, &v, 4); p += 4; }
void PutText(char*& p, const wchar_t* text) {
    if (!text) text = L"";
    size_t bytes = (wcslen(text) + 1) * 2 - 2;
    memcpy(p, text, bytes);
    p += bytes;
}

void EnqueueV(const wchar_t* file, int line, const wchar_t* fmt, va_list ap) {
    if (!g_lockReady) return;
    wchar_t msg[0x104];
    if (vswprintf_s(msg, 0x104, fmt ? fmt : L"", ap) < 0) msg[0x103] = L'\0';
    const wchar_t* base = BaseName(file);
    size_t size = 2 + (wcslen(kPrefix1) * 2) + 2 + (wcslen(kPrefix2) * 2) +
                  2 + (wcslen(base) * 2) + 4 + 2 + (wcslen(msg) * 2);
    Record* r = new Record;
    r->bytes = new char[size];
    char* p = r->bytes;
    Put16(p, (unsigned short)(wcslen(kPrefix1) * 2)); PutText(p, kPrefix1);
    Put16(p, (unsigned short)(wcslen(kPrefix2) * 2)); PutText(p, kPrefix2);
    Put16(p, (unsigned short)(wcslen(base) * 2)); PutText(p, base);
    Put32(p, (unsigned int)line);
    Put16(p, (unsigned short)(wcslen(msg) * 2)); PutText(p, msg);
    r->length = (DWORD)(p - r->bytes);

    EnterCriticalSection(&g_lock);
    if (g_count < kMaxQueued) {
        r->next = NULL;
        if (g_tail) g_tail->next = r; else g_head = r;
        g_tail = r;
        ++g_count;
        SetEvent(g_queueEvent);
    } else {
        delete r;
    }
    LeaveCriticalSection(&g_lock);
}

void SendQueued(Record* head) {
    while (head) {
        Record* next = head->next;
        if (g_destinationEnabled && g_socket != INVALID_SOCKET) {
            WSABUF buf;
            buf.buf = head->bytes + head->sent;
            buf.len = head->length - head->sent;
            DWORD sent = 0;
            if (WSASend(g_socket, &buf, 1, &sent, 0, NULL, NULL) == 0) {
                head->sent += sent;
                if (head->sent < head->length) {
                    EnterCriticalSection(&g_lock);
                    head->next = g_head;
                    g_head = head;
                    if (!g_tail) g_tail = head;
                    ++g_count;
                    LeaveCriticalSection(&g_lock);
                    head = next;
                    continue;
                }
            }
        }
        delete head;
        head = next;
    }
    EnterCriticalSection(&g_lock);
    if (!g_head) g_count = 0;
    LeaveCriticalSection(&g_lock);
}

DWORD WINAPI SenderThread(void*) {
    HANDLE handles[2];
    handles[0] = g_queueEvent;
    handles[1] = g_socketEvent;
    while (g_running) {
        DWORD count = g_socketEvent ? 2 : 1;
        DWORD wait = WaitForMultipleObjects(count, handles, FALSE, 1000);
        if (wait == WAIT_OBJECT_0) {
            ResetEvent(g_queueEvent);
            EnterCriticalSection(&g_lock);
            Record* head = g_head;
            g_head = g_tail = NULL;
            g_count = 0;
            LeaveCriticalSection(&g_lock);
            SendQueued(head);
        } else if (wait == WAIT_OBJECT_0 + 1) {
            WSANETWORKEVENTS events;
            memset(&events, 0, sizeof(events));
            if (WSAEnumNetworkEvents(g_socket, g_socketEvent, &events) == 0) {
                if (events.lNetworkEvents & (FD_CLOSE | FD_CONNECT)) {
                    if (events.lNetworkEvents & FD_CLOSE) {
                        closesocket(g_socket);
                        g_socket = INVALID_SOCKET;
                        Sleep(3000);
                    }
                }
            }
        }
    }
    return 0;
}

void AssertHandler(const wchar_t* file, int line, const wchar_t* fmt, va_list args) {
    EnqueueV(file, line, fmt, args);
}

} // anonymous namespace

class AlertSender {
public:
    static bool Open(const wchar_t* ip, unsigned short port);
    static void shutdown();
};

bool AlertSender::Open(const wchar_t* ip, unsigned short port) {
    if (!g_lockReady) return false;
    if (!g_destinationEnabled) {
        WSAStartup(MAKEWORD(2, 2), &g_wsa);
        g_socketEvent = WSACreateEvent();
    }
    memset(&g_address, 0, sizeof(g_address));
    g_address.sin_family = AF_INET;
    g_address.sin_port = htons(port);
    if (!ip || InetPtonW(AF_INET, ip, &g_address.sin_addr) != 1) return false;
    if (g_socket != INVALID_SOCKET) closesocket(g_socket);
    g_socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (g_socket == INVALID_SOCKET) return false;
    WSAEventSelect(g_socket, g_socketEvent, FD_READ | FD_WRITE | FD_CLOSE | FD_CONNECT);
    connect(g_socket, (sockaddr*)&g_address, sizeof(g_address));
    g_destinationEnabled = true;
    return true;
}

void AlertSender::shutdown() {
    g_running = false;
    if (g_thread) { WaitForSingleObject(g_thread, 2000); CloseHandle(g_thread); g_thread = NULL; }
    if (g_socket != INVALID_SOCKET) { closesocket(g_socket); g_socket = INVALID_SOCKET; }
    if (g_socketEvent) { WSACloseEvent(g_socketEvent); g_socketEvent = NULL; }
    if (g_queueEvent) { CloseHandle(g_queueEvent); g_queueEvent = NULL; }
    while (g_head) { Record* n = g_head->next; delete g_head; g_head = n; }
    g_tail = NULL;
    g_count = 0;
    if (g_lockReady) { DeleteCriticalSection(&g_lock); g_lockReady = false; }
    SetAssertFailHandler(NULL);
}

void AlertSender_Startup() {
    if (g_lockReady) return;
    InitializeCriticalSectionAndSpinCount(&g_lock, 4000);
    g_lockReady = true;
    g_queueEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    g_running = true;
    DWORD tid = 0;
    g_thread = CreateThread(NULL, 0, SenderThread, NULL, 0, &tid);
    SetAssertFailHandler(AssertHandler);
}

void AlertSender_Shutdown() { AlertSender::shutdown(); }

bool AlertSender_Open(const wchar_t* ip, unsigned short port) { return AlertSender::Open(ip, port); }

} // namespace blood
