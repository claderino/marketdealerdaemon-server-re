// BloodLib - timing wheel + heap (original: source\Timer.cpp).
#include "Timer.h"
#include "NetworkInternal.h"
#include "Log.h"

SOURCE_FILE("Timer.cpp");

namespace blood {

struct TimerBucket { u32 index; Timer* head; Timer* tail; };

struct TimerQueue::Impl {
    CRITICAL_SECTION lock;
    TimerBucket* wheel;
    Timer** heap;
    u32 heapCount;
    u32 heapCapacity;
    u32 cursor;

    Impl() : wheel(NULL), heap(NULL), heapCount(0), heapCapacity(0), cursor(0) {
        InitializeCriticalSection(&lock);
    }
    ~Impl() { DeleteCriticalSection(&lock); }
};

Timer::Timer()
    : dueTick_(0), dueTick(0), index_(-1), bucket_(-1), inHeap_(false),
      callbackArg(NULL), callback(NULL), extra(0), prev_(NULL), next_(NULL) {
    memset(&time, 0, sizeof(time));
}

Timer::~Timer() {}
u32 Timer::EventClass() { return 0x81; }
bool Timer::HandleEvent(OVERLAPPED*, u32) { HandleEvent(); return true; }
void Timer::SetTime() { GetLocalTime(&time); }

TimerQueue::TimerQueue() : resolutionMs(0), bucketCount(0), impl_(new Impl) {}
TimerQueue::~TimerQueue() {
    Finalize();
    delete impl_;
    impl_ = NULL;
}

bool TimerQueue::Initialize(u32 resolutionMs_, u32 bucketCount_) {
    if (impl_->wheel != NULL) {
        CRASH(0x29, L"== CRASH == ASSERT CRASH", L"timer", L"TimerQueue::Initialize");
        return false;
    }
    resolutionMs = resolutionMs_ ? resolutionMs_ : 1;
    bucketCount = bucketCount_ ? bucketCount_ : 1;
    impl_->wheel = new TimerBucket[bucketCount];
    for (u32 i = 0; i < bucketCount; ++i) {
        impl_->wheel[i].index = i;
        impl_->wheel[i].head = impl_->wheel[i].tail = NULL;
    }
    impl_->heapCapacity = bucketCount > 16 ? bucketCount : 16;
    impl_->heap = new Timer*[impl_->heapCapacity];
    impl_->heapCount = 0;
    impl_->cursor = 0;
    return true;
}

void TimerQueue::AppendToBucket(u32 idx, Timer* t) {
    TimerBucket& b = impl_->wheel[idx];
    t->prev_ = b.tail;
    t->next_ = NULL;
    if (b.tail) b.tail->next_ = t;
    else b.head = t;
    b.tail = t;
}

void TimerQueue::UnlinkFromBucket(u32 idx, Timer* t) {
    TimerBucket& b = impl_->wheel[idx];
    if (t->prev_) t->prev_->next_ = t->next_;
    else b.head = t->next_;
    if (t->next_) t->next_->prev_ = t->prev_;
    else b.tail = t->prev_;
    t->prev_ = t->next_ = NULL;
}

void TimerQueue::HeapPush(Timer* t) {
    Impl* impl = impl_;
    if (impl->heapCount == impl->heapCapacity) {
        u32 cap = impl->heapCapacity * 2;
        Timer** h = new Timer*[cap];
        memcpy(h, impl->heap, sizeof(Timer*) * impl->heapCount);
        delete[] impl->heap;
        impl->heap = h;
        impl->heapCapacity = cap;
    }
    u32 i = impl->heapCount++;
    while (i > 0) {
        u32 parent = (i - 1) / 2;
        if (impl->heap[parent]->dueTick_ <= t->dueTick_) break;
        impl->heap[i] = impl->heap[parent];
        i = parent;
    }
    impl->heap[i] = t;
}

void TimerQueue::HeapPop() {
    Impl* impl = impl_;
    if (impl->heapCount == 0) return;
    Timer* last = impl->heap[--impl->heapCount];
    if (impl->heapCount == 0) return;
    u32 i = 0;
    while (true) {
        u32 child = i * 2 + 1;
        if (child >= impl->heapCount) break;
        if (child + 1 < impl->heapCount &&
            impl->heap[child + 1]->dueTick_ < impl->heap[child]->dueTick_) ++child;
        if (last->dueTick_ <= impl->heap[child]->dueTick_) break;
        impl->heap[i] = impl->heap[child];
        i = child;
    }
    impl->heap[i] = last;
}

bool TimerQueue::Add(u32 delayMs, Timer* timer) {
    if (timer == NULL || timer->index_ != -1) {
        CRASH(0x9B, L"== CRASH == ASSERT CRASH", L"timer", L"TimerQueue::Add");
        return false;
    }
    Impl* impl = impl_;
    EnterCriticalSection(&impl->lock);
    timer->AddRef();   // the queue owns one reference until Remove/Update/Finalize
    timer->dueTick_ = DaemonMillis() + delayMs;
    timer->dueTick = (u32)timer->dueTick_;
    u32 ticks = delayMs / resolutionMs;
    if (ticks < bucketCount) {
        u32 idx = (impl->cursor + ticks) % bucketCount;
        AppendToBucket(idx, timer);
        timer->index_ = (int)idx;
        timer->bucket_ = (int)idx;
        timer->inHeap_ = false;
    } else {
        HeapPush(timer);
        timer->inHeap_ = true;
        timer->bucket_ = -1;
        timer->index_ = (int)bucketCount + (int)impl->heapCount - 1;
    }
    LeaveCriticalSection(&impl->lock);
    return true;
}

bool TimerQueue::Remove(Timer* timer) {
    if (timer == NULL) {
        CRASH(0xB7, L"== CRASH == ASSERT CRASH", L"timer", L"TimerQueue::Remove");
        return false;
    }
    Impl* impl = impl_;
    EnterCriticalSection(&impl->lock);
    int idx = timer->index_;
    if (idx < 0) {
        LeaveCriticalSection(&impl->lock);
        LOG(1, 0xC4, L"TimerQueue::Remove() Error, timer index = %d",
            L"timer", L"TimerQueue::Remove", idx);
        return false;
    }
    if ((u32)idx < bucketCount) {
        UnlinkFromBucket((u32)idx, timer);
    } else {
        u32 found = 0;
        for (; found < impl->heapCount; ++found) {
            if (impl->heap[found] == timer) break;
        }
        if (found < impl->heapCount) {
            for (u32 i = found; i + 1 < impl->heapCount; ++i) impl->heap[i] = impl->heap[i + 1];
            --impl->heapCount;
        }
    }
    timer->index_ = -1;
    timer->inHeap_ = false;
    timer->prev_ = timer->next_ = NULL;
    LeaveCriticalSection(&impl->lock);
    timer->Release();
    return true;
}

Timer* TimerQueue::DetachBucket(u32 idx) {
    TimerBucket& b = impl_->wheel[idx];
    Timer* head = b.head;
    for (Timer* t = head; t != NULL; t = t->next_) t->index_ = -1;
    b.head = b.tail = NULL;
    return head;
}

void TimerQueue::Update() {
    Impl* impl = impl_;
    EnterCriticalSection(&impl->lock);
    impl->cursor = (impl->cursor + 1) % bucketCount;
    Timer* fired = DetachBucket(impl->cursor);
    u64 now = DaemonMillis();
    while (impl->heapCount > 0 && impl->heap[0]->dueTick_ <= now) {
        Timer* t = impl->heap[0];
        HeapPop();
        u32 idx = (bucketCount - 1 + impl->cursor) % bucketCount;
        t->index_ = (int)idx;
        t->bucket_ = (int)idx;
        t->inHeap_ = false;
        AppendToBucket(idx, t);
    }
    LeaveCriticalSection(&impl->lock);
    // The queue's reference is handed to the fired list; each timer fires exactly once.
    while (fired != NULL) {
        Timer* next = fired->next_;
        fired->prev_ = fired->next_ = NULL;
        fired->HandleEvent();
        fired->Release();
        fired = next;
    }
}

void TimerQueue::Finalize() {
    Impl* impl = impl_;
    Timer* fired = NULL;
    EnterCriticalSection(&impl->lock);
    for (u32 i = 0; i < bucketCount; ++i) {
        Timer* list = DetachBucket(i);
        if (list == NULL) continue;
        Timer* tail = list;
        while (tail->next_) tail = tail->next_;
        tail->next_ = fired;
        if (fired) fired->prev_ = tail;
        fired = list;
    }
    for (u32 i = 0; i < impl->heapCount; ++i) {
        Timer* t = impl->heap[i];
        t->index_ = -1;
        t->inHeap_ = false;
        t->prev_ = NULL;
        t->next_ = fired;
        if (fired) fired->prev_ = t;
        fired = t;
    }
    impl->heapCount = 0;
    LeaveCriticalSection(&impl->lock);
    while (fired != NULL) {
        Timer* next = fired->next_;
        fired->prev_ = fired->next_ = NULL;
        fired->HandleEvent();
        fired->Release();
        fired = next;
    }
}

} // namespace blood
