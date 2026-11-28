// BloodLib - IOCP worker thread (original: source\IoWorkerThread.cpp).
#include "NetworkInternal.h"
#include "Log.h"
#include <time.h>

SOURCE_FILE("IoWorkerThread.cpp");

namespace blood {

IoWorkerThread::IoWorkerThread() : id_(0), failedHandler_(NULL) {}
IoWorkerThread::~IoWorkerThread() {}

bool IoWorkerThread::Init(u32 id, FailedEventObjectHandler failedHandler) {
    if (id < 1) {
        CRASH(0x28, L"== CRASH == ASSERT CRASH", L"worker", L"IoWorkerThread::Init");
        return false;
    }
    id_ = id;
    failedHandler_ = failedHandler;
    return true;
}

void IoWorkerThread::Stop() {
    running = false;
    HANDLE iocp = NetIocp();
    if (iocp != NULL && iocp != INVALID_HANDLE_VALUE) {
        PostQueuedCompletionStatus(iocp, 0, 0, NULL);   // wake this loop so it sees the flag
    }
}

bool IoWorkerThread::Run() {
    HANDLE iocp = NetIocp();
    srand(id_ + (unsigned)time(NULL));
    for (;;) {
        if (!running) {
            LOG(1, 0x59, L"[worker], run flag has off; stop, id: %d",
                L"worker", L"IoWorkerThread::Run", (int)id_);
            LOG(1, 0x87, L"[worker], stopped, id: %d",
                L"worker", L"IoWorkerThread::Run", (int)id_);
            return true;
        }
        DWORD bytes = 0;
        ULONG_PTR key = 0;
        OVERLAPPED* ov = NULL;
        BOOL ok = GetQueuedCompletionStatus(iocp, &bytes, &key, &ov, 1000);
        if (!ok) {
            if (key == 0 || ov == NULL) {
                DWORD err = GetLastError();
                if (err != WAIT_TIMEOUT) {
                    LOG(1, 0x82, L"[worker], IOCP error, error: %d",
                        L"worker", L"IoWorkerThread::Run", (int)err);
                }
            } else {
                // Completion with an error still has an event object: run its failure path.
                EventObject* obj = reinterpret_cast<EventObject*>(key);
                obj->AddRef();
                if (!obj->OnFailedEvent(ov) && failedHandler_ != NULL) failedHandler_(obj, ov);
                obj->Release();
            }
            continue;
        }
        if (key == 0) continue;   // the wake-up posted by Stop()
        if (reinterpret_cast<EventObject*>(key) == NetTerminationEvent()) {
            NetTerminationEvent()->Release();   // reference posted by Finalize
            LOG(1, 0x62, L"[worker], catch terminiate event, id: %d",
                L"worker", L"IoWorkerThread::Run", (int)id_);
            return true;
        }
        EventObject* obj = reinterpret_cast<EventObject*>(key);
        obj->AddRef();
        if (!obj->HandleEvent(ov, bytes)) {
            LOG(1, 0x6D, L"[worker], event object handle failed, id: %d",
                L"worker", L"IoWorkerThread::Run", (int)id_);
            if (failedHandler_ != NULL) failedHandler_(obj, ov);
        }
        obj->Release();
    }
}

} // namespace blood
