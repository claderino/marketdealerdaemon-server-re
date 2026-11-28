// BloodLib - thread manager (original: source\Thread.cpp).
#include "Thread.h"
#include <process.h>

SOURCE_FILE("Thread.cpp");

namespace blood {

struct ThreadManager::Impl {
    ThreadObject** objects;
    HANDLE* handles;
    u32 count;
    CRITICAL_SECTION lock;

    Impl() : objects(NULL), handles(NULL), count(0) {
        InitializeCriticalSection(&lock);
    }
    ~Impl() { DeleteCriticalSection(&lock); }
};

ThreadManager::ThreadManager() : impl_(new Impl) {}

ThreadManager::~ThreadManager() {
    Finalize();
    delete impl_;
    impl_ = NULL;
}

bool ThreadManager::Init(u32 count) {
    if (impl_->objects != NULL) return false;
    impl_->objects = new ThreadObject*[count];
    impl_->handles = new HANDLE[count];
    memset(impl_->objects, 0, sizeof(ThreadObject*) * count);
    memset(impl_->handles, 0, sizeof(HANDLE) * count);
    impl_->count = count;
    return true;
}

static unsigned __stdcall ThreadProc(void* arg) {
    ThreadObject* obj = static_cast<ThreadObject*>(arg);
    if (obj == NULL) return 0;
    obj->threadId = GetCurrentThreadId();
    obj->running = true;
    obj->Run();
    obj->running = false;
    return 0;
}

bool ThreadManager::Start(ThreadObject* obj) {
    if (obj == NULL) return false;
    u32 slot = impl_->count;
    for (u32 i = 0; i < impl_->count; ++i) {
        if (impl_->objects[i] == NULL) { slot = i; break; }
    }
    if (slot == impl_->count) return false;
    obj->AddRef();   // held until the thread is stopped
    unsigned tid = 0;
    HANDLE h = (HANDLE)_beginthreadex(NULL, 0, ThreadProc, obj, 0, &tid);
    if (h == 0) {
        obj->Release();
        return false;
    }
    impl_->objects[slot] = obj;
    impl_->handles[slot] = h;
    return true;
}

bool ThreadManager::StopOne(u32 index, u32 waitMs, bool terminate, bool remove) {
    if (index >= impl_->count || impl_->objects[index] == NULL) return false;
    ThreadObject* obj = impl_->objects[index];
    HANDLE h = impl_->handles[index];
    obj->Stop();
    DWORD r = WaitForSingleObject(h, waitMs);
    if (r != WAIT_OBJECT_0 && terminate) TerminateThread(h, 0);
    if (remove) {
        CloseHandle(h);
        impl_->handles[index] = NULL;
        impl_->objects[index] = NULL;
        obj->Release();
    }
    return r == WAIT_OBJECT_0;
}

bool ThreadManager::Stop(ThreadObject* obj, u32 waitMs, bool terminate, bool remove) {
    if (obj == NULL) return false;
    for (u32 i = 0; i < impl_->count; ++i) {
        if (impl_->objects[i] == obj) return StopOne(i, waitMs, terminate, remove);
    }
    return false;
}

void ThreadManager::StopAll(u32 waitMs) {
    for (u32 i = 0; i < impl_->count; ++i) {
        if (impl_->objects[i] != NULL) StopOne(i, waitMs, true, true);
    }
}

void ThreadManager::Finalize() {
    StopAll(2000);
    delete[] impl_->objects;
    delete[] impl_->handles;
    impl_->objects = NULL;
    impl_->handles = NULL;
    impl_->count = 0;
}

} // namespace blood
