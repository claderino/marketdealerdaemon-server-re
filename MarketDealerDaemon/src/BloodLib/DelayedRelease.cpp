// BloodLib - deferred reference releases (original: source\DelayedRelease.cpp).
#include "DelayedRelease.h"
#include "NetworkInternal.h"
#include "Log.h"

SOURCE_FILE("DelayedRelease.cpp");

namespace blood {

namespace {
struct DelayedNode {
    DelayedNode* next;
    u64 deadline;
    DelayedReleaseCallback callback;
    RefCntObject* ref1;
    RefCntObject* ref2;
    RefCntObject* ref3;
};

void DrainNodes(DelayedNode* node) {
    while (node != NULL) {
        DelayedNode* next = node->next;
        if (node->callback != NULL) node->callback(node->ref1, node->ref2);
        if (node->ref1 != NULL) node->ref1->Release();
        if (node->ref2 != NULL) node->ref2->Release();
        if (node->ref3 != NULL) node->ref3->Release();
        free(node);
        node = next;
    }
}

bool DrainJob(DelegateJob* job, OVERLAPPED*, u32) {
    DrainNodes(reinterpret_cast<DelayedNode*>(job->context()));
    job->Release();   // the completion key's reference
    return true;
}
} // namespace

struct DelayedRelease::Impl {
    CRITICAL_SECTION lock;
    DelayedNode* head;
    u64 sequence;

    Impl() : head(NULL), sequence(0) { InitializeCriticalSection(&lock); }
    ~Impl() { DeleteCriticalSection(&lock); }
};

DelayedRelease::DelayedRelease() : impl_(new Impl) {}
DelayedRelease::~DelayedRelease() {
    DelayedNode* list = NULL;
    EnterCriticalSection(&impl_->lock);
    list = impl_->head;
    impl_->head = NULL;
    LeaveCriticalSection(&impl_->lock);
    DrainNodes(list);
    delete impl_;
    impl_ = NULL;
}

bool DelayedRelease::Enqueue(u64 deadlineTick, DelayedReleaseCallback callback,
                              RefCntObject* ref1, RefCntObject* ref2, RefCntObject* ref3) {
    DelayedNode* node = (DelayedNode*)malloc(sizeof(DelayedNode));
    if (node == NULL) {
        LOG(0, 0x29,
            L"[delayed release], allocation failed, callback:%p, ref1:%p, ref2:%p, ref3:%p",
            L"delayed release", L"DelayedRelease::Enqueue",
            (void*)callback, ref1, ref2, ref3);
        return false;
    }
    node->deadline = deadlineTick;
    node->callback = callback;
    node->ref1 = ref1;
    node->ref2 = ref2;
    node->ref3 = ref3;
    if (ref1) ref1->AddRef();
    if (ref2) ref2->AddRef();
    if (ref3) ref3->AddRef();
    EnterCriticalSection(&impl_->lock);
    node->next = impl_->head;
    impl_->head = node;
    LeaveCriticalSection(&impl_->lock);
    return true;
}

void DelayedRelease::Flush(u64 nowTick) {
    DelayedNode* list = NULL;
    DelayedNode* tail = NULL;
    EnterCriticalSection(&impl_->lock);
    DelayedNode** link = &impl_->head;
    while (*link != NULL) {
        DelayedNode* node = *link;
        // UNVERIFIED: the original compares (now - deadline) with a threshold stored in a
        // reused CRITICAL_SECTION field (SpinCount + 4); its unit was never established.
        // A deadline not in the future is undeniably expired.
        if (node->deadline > nowTick) {
            link = &node->next;
            continue;
        }
        *link = node->next;
        node->next = NULL;
        if (tail) tail->next = node;
        else list = node;
        tail = node;
    }
    LeaveCriticalSection(&impl_->lock);
    if (list == NULL) return;
    HANDLE iocp = NetIocp();
    if (iocp == NULL || iocp == INVALID_HANDLE_VALUE) {
        DrainNodes(list);
        return;
    }
    DelegateJob* job = new DelegateJob(kPumpEventClass, ++impl_->sequence, &DrainJob, list);
    if (PostQueuedCompletionStatus(iocp, 0, (ULONG_PTR)job, NULL) == FALSE) {
        DrainJob(job, NULL, 0);   // inline fallback: releases the job itself
    }
}

void DelayedRelease::FlushAll() {
    DelayedNode* list = NULL;
    EnterCriticalSection(&impl_->lock);
    list = impl_->head;
    impl_->head = NULL;
    LeaveCriticalSection(&impl_->lock);
    DrainNodes(list);
}

DelegateJob::DelegateJob(u32 eventClass, u64 id, Handler handler, void* context)
    : eventClass_(eventClass), id_(id), handler_(handler), context_(context) {}
bool DelegateJob::HandleEvent(OVERLAPPED* ov, u32 bytes) {
    return handler_(this, ov, bytes);
}

} // namespace blood
