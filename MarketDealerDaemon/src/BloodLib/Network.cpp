// BloodLib - IOCP network core (original: source\Network.cpp).
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#include "NetworkInternal.h"
#include "Log.h"

SOURCE_FILE("Network.cpp");

namespace blood {

// ---------------------------------------------------------------------------------------------
// Globals of the original Network module.
// ---------------------------------------------------------------------------------------------
BloodAcceptExFn             g_acceptEx = NULL;
BloodGetAcceptExSockaddrsFn g_getAcceptExSockaddrs = NULL;
BloodConnectExFn            g_connectEx = NULL;
BloodDisconnectExFn         g_disconnectEx = NULL;

static Network* g_network = NULL;
static ThreadManager g_workerMgr;
static bool g_netRunning = false;
static u32 g_cryptCounter = 0;
static long g_initCount = 0;
static TerminationEvent g_terminationEvent;
static Port* g_ports[24] = { 0 };

bool IsNetRunning() { return g_netRunning; }
HANDLE NetIocp() { return g_network ? g_network->iocp() : INVALID_HANDLE_VALUE; }
TerminationEvent* NetTerminationEvent() { return &g_terminationEvent; }

struct Network::Impl { };

Network* Network::Instance() { return g_network; }

Network::Network()
    : impl_(new Impl), iocp_(INVALID_HANDLE_VALUE), terminated_(false),
      workerCount_(0), failedHandler_(NULL) {
    if (g_network != NULL) {
        CRASH(0x34, L"== CRASH == ASSERT CRASH", L"network", L"Network::ctor");
    }
}

Network::~Network() {
    delete impl_;
    impl_ = NULL;
    if (g_network == this) g_network = NULL;
}

Network* Network::Create() {
    if (g_network != NULL) {
        CRASH(0x152, L"== CRASH == ASSERT CRASH", L"network", L"Network::Create");
    }
    Network* net = new Network;
    if (net == NULL) {
        CRASH(0x156, L"== CRASH == ASSERT CRASH", L"network", L"Network::Create");
        return NULL;
    }
    g_network = net;
    WSADATA data;
    int err = WSAStartup(0x0202, &data);
    if (err != 0) {
        LOG0(0, 0x15A, L"WSAStartup", (u32)WSAGetLastError());
        delete net;
        return NULL;
    }
    return net;
}

// GUIDs of the four Winsock extension functions (Network.cpp sub_31690).
static const GUID kGuidAcceptEx = {
    0xb5367df1, 0xcbac, 0x11cf, { 0x95, 0xca, 0x00, 0x80, 0x5f, 0x48, 0xa1, 0x92 }
};
static const GUID kGuidGetAcceptExSockaddrs = {
    0xb5367df2, 0xcbac, 0x11cf, { 0x95, 0xca, 0x00, 0x80, 0x5f, 0x48, 0xa1, 0x92 }
};
static const GUID kGuidConnectEx = {
    0x25a207b9, 0xddf3, 0x4660, { 0x8e, 0xe9, 0x76, 0xe5, 0x8c, 0x74, 0x06, 0x3e }
};
static const GUID kGuidDisconnectEx = {
    0x7fda2e11, 0x8630, 0x436f, { 0xa0, 0x31, 0xf5, 0x36, 0xa6, 0xee, 0xc1, 0x57 }
};

static bool ResolveOne(SOCKET s, const GUID& guid, void** out, int line) {
    if (*out != NULL) return true;
    DWORD bytes = 0;
    int r = WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER,
                     const_cast<GUID*>(&guid), sizeof(GUID), out,
                     sizeof(void*), &bytes, NULL, NULL);
    if (r == SOCKET_ERROR) {
        LOG0(0, line, L"WSAIoctl()", (u32)WSAGetLastError());
        return false;
    }
    return true;
}

static bool ResolveWinsockExtensions() {
    SOCKET s = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, 0, WSA_FLAG_OVERLAPPED);
    if (s == INVALID_SOCKET) {
        LOG0(0, 0x192, L"WSASocket()", (u32)WSAGetLastError());
        return false;
    }
    bool ok = ResolveOne(s, kGuidAcceptEx, (void**)&g_acceptEx, 0x19D) &&
              ResolveOne(s, kGuidGetAcceptExSockaddrs, (void**)&g_getAcceptExSockaddrs, 0x1AA) &&
              ResolveOne(s, kGuidConnectEx, (void**)&g_connectEx, 0x1B7) &&
              ResolveOne(s, kGuidDisconnectEx, (void**)&g_disconnectEx, 0x1C4);
    closesocket(s);
    return ok;
}

bool Network::Initialize(u32 workerCount) {
    if (g_network == NULL) {
        CRASH(0x50, L"== CRASH == ASSERT CRASH", L"network", L"Network::Initialize");
        return false;
    }
    // The daemon lifecycle and the application setup both request network startup. The second
    // request must reuse the existing IOCP/workers rather than creating a second worker manager.
    if (g_initCount > 0 && iocp_ != NULL && iocp_ != INVALID_HANDLE_VALUE) return true;
    if (!ResolveWinsockExtensions()) return false;
    g_netRunning = true;
    iocp_ = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 0);
    if (iocp_ == NULL || iocp_ == INVALID_HANDLE_VALUE) {
        LOG0(0, 0x59, L"CreateIoCompletionPort", (u32)GetLastError());
        g_netRunning = false;
        return false;
    }
    if (!InitWorkers(workerCount)) {
        LOG(0, 0x60, L"Worker Thread Initialize Error", L"network", L"Network::Initialize");
        return false;
    }
    InterlockedIncrement(&g_initCount);
    // The original "crypt module" guard: only the FIRST Initialize is accepted. Keep the counter
    // and its misleading log line, but there is no crypto in this reconstruction.
    if (g_cryptCounter <= 0) {
        g_cryptCounter = 4000;
        return true;
    }
    LOG(0, 0x67, L"Crypt Module initialized failed(%d)", L"network", L"Network::Initialize", 4);
    return false;
}

bool Network::InitWorkers(u32 count) {
    if (count == 0) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        count = si.dwNumberOfProcessors * 2;
    }
    if (!g_workerMgr.Init(count)) return false;
    workerCount_ = count;
    for (u32 i = 0; i < count; ++i) {
        IoWorkerThread* w = new IoWorkerThread;
        if (w == NULL) return false;
        w->Init(i + 1, failedHandler_);
        if (!g_workerMgr.Start(w)) {
            w->Release();
            return false;
        }
        w->Release();   // ThreadManager keeps its own reference until StopAll
    }
    Sleep(1000);
    return true;
}

void Network::Finalize() {
    terminated_ = true;
    g_netRunning = false;
    if (iocp_ != NULL && iocp_ != INVALID_HANDLE_VALUE) {
        // Original: post the termination completion key, then stop/wait at most 2000 ms per worker.
        TerminationEvent* te = NetTerminationEvent();
        te->AddRef();
        PostQueuedCompletionStatus(iocp_, 0, (ULONG_PTR)te, NULL);
        g_workerMgr.StopAll(2000);
        g_workerMgr.Finalize();

        for (u32 i = 0; i < 24; ++i) {
            Port* p = g_ports[i];
            if (p == NULL) continue;
            p->Stop();
            p->Clear();
            p->Release();
            g_ports[i] = NULL;
        }
        CloseHandle(iocp_);
        iocp_ = INVALID_HANDLE_VALUE;
    }
    InterlockedDecrement(&g_initCount);
}

bool Network::OpenPort(u32 id, u16 listenPort, u32 type, ChannelManager* manager, u32 maxSessions) {
    if (id == 0 || id > 24) {
        CRASH(0xAA, L"== CRASH == ASSERT CRASH", L"network", L"Network::OpenPort");
        return false;
    }
    if (type != 2 && type != 3) {
        CRASH(0xAF, L"== CRASH == ASSERT CRASH", L"network", L"Network::OpenPort");
        return false;
    }
    if (g_ports[id - 1] != NULL) {
        CRASH(0xB1, L"== CRASH == ASSERT CRASH", L"network", L"Network::OpenPort");
        return false;
    }
    if (maxSessions == 0) {
        u32 defaultCap = (type == 2 || type == 3) ? 16 : 16;
        maxSessions = workerCount_ * 2 + 1;
        if (maxSessions < defaultCap) maxSessions = defaultCap;
    }
    Port* p = new Port;
    if (p == NULL) {
        CRASH(0x156, L"== CRASH == ASSERT CRASH", L"network", L"Network::OpenPort");
        return false;
    }
    if (!p->Initialize(id, listenPort, maxSessions, type, iocp_, manager)) {
        p->Release();
        return false;
    }
    if (listenPort != 0) {
        if (p->listener() == NULL) {
            LOG(0, 0x14A, L"Initialize first!", L"port", L"Network::OpenPort");
            p->Clear();
            p->Release();
            return false;
        }
        p->Start();
    }
    p->initialized = true;
    g_ports[id - 1] = p;
    return true;
}

bool Network::StartPort(u32 id) {
    if (id == 0 || id > 24 || g_ports[id - 1] == NULL) {
        CRASH(0xD1, L"== CRASH == ASSERT CRASH", L"network", L"Network::StartPort");
        return false;
    }
    Port* p = g_ports[id - 1];
    if (p->listenPort_ != 0) {
        if (p->listener() == NULL) {
            LOG(0, 0x14A, L"Initialize first!", L"port", L"Network::StartPort");
            return false;
        }
        p->Start();
    }
    p->initialized = true;
    return true;
}

bool Network::StopPort(u32 id) {
    if (id == 0 || id > 24 || g_ports[id - 1] == NULL) {
        CRASH(0xD7, L"== CRASH == ASSERT CRASH", L"network", L"Network::StopPort");
        return false;
    }
    g_ports[id - 1]->Stop();
    return true;
}

Port* Network::FindPort(u32 id) {
    if (id == 0 || id > 24) return NULL;
    return g_ports[id - 1];
}

bool WideToInetAddr(const wchar_t* ip, in_addr* out) {
    char buf[32] = { 0 };
    if (ip == NULL) return false;
    WideCharToMultiByte(CP_ACP, 0, ip, -1, buf, sizeof(buf) - 1, NULL, NULL);
    in_addr a;
    a.S_un.S_addr = inet_addr(buf);
    if (out) *out = a;
    return a.S_un.S_addr != INADDR_NONE;
}

const wchar_t* IpToWideString(u32 ipv4NetworkOrder) {
    // Original: thread-local scratch at TLS+0x40 (ANSI) and TLS+0x60 (wide).
    static __declspec(thread) char ansi[32];
    static __declspec(thread) wchar_t wide[31];
    in_addr a;
    a.S_un.S_addr = ipv4NetworkOrder;
    wide[0] = 0;
    ansi[0] = 0;
    const char* p = inet_ntoa(a);
    if (p != NULL) strcpy_s(ansi, sizeof(ansi), p);
    MultiByteToWideChar(CP_ACP, 0, ansi, -1, wide, 31);
    return wide;
}

} // namespace blood
