// BloodLib - thread objects, IOCP event objects, worker threads (original: Thread.cpp, IoWorkerThread.cpp).
#pragma once
#include "BloodLib.h"

namespace blood {

// A thread created through ThreadManager.  vtable: +0x10 name, +0x18 Run, +0x20 Stop.
class ThreadObject : public RefCntObject {
public:
    ThreadObject() : threadId(0), running(false) {}
    virtual bool Run() = 0;                                  // thread body; returns when the thread ends
    virtual void Stop() = 0;                                 // asks Run to return
    virtual const wchar_t* Name() const { return L""; }
    virtual ~ThreadObject() {}

    u32 threadId;
    bool running;
};

class ThreadManager {
public:
    ThreadManager();
    ~ThreadManager();

    bool Init(u32 count);                                    // sub_34B10
    bool Start(ThreadObject* obj);                           // sub_34B80 (_beginthreadex)
    bool Stop(ThreadObject* obj, u32 waitMs, bool terminate, bool remove);   // sub_34C80
    void StopAll(u32 waitMs);                                // sub_34D20
    void Finalize();                                         // sub_34A90

private:
    ThreadManager(const ThreadManager&);
    ThreadManager& operator=(const ThreadManager&);
    bool StopOne(u32 index, u32 waitMs, bool terminate, bool remove);  // sub_34DF0
    struct Impl;
    Impl* impl_;
};

// Object posted as an IOCP completion key (Session, Listener, pump jobs, timer jobs).
// The worker thread dispatches:  key->EventClass()  decides how to interpret the completion and
// key->HandleEvent(overlapped, bytes) performs it.
class EventObject : public RefCntObject {
public:
    virtual u32 EventClass() = 0;                            // +0x20: 2 listener, 3 session, 0x80 pump job
    virtual bool HandleEvent(OVERLAPPED* ov, u32 bytes) = 0; // +0x28
    virtual bool OnFailedEvent(OVERLAPPED* ov) { return false; }
};

// Called by a worker when an event object's HandleEvent / OnFailedEvent returns false.
typedef bool (*FailedEventObjectHandler)(EventObject* obj, OVERLAPPED* ov);

class IoWorkerThread : public ThreadObject {
public:
    IoWorkerThread();
    ~IoWorkerThread();

    bool Init(u32 id, FailedEventObjectHandler failedHandler);   // sub_3D050
    bool Run() override;                                          // sub_3D110
    void Stop() override;                                         // sub_3D0F0: posts an empty completion (key 0)
    const wchar_t* Name() const override { return L"IoWorker"; }

    u32 id_;
    FailedEventObjectHandler failedHandler_;
};

} // namespace blood
