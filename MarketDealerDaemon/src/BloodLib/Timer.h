// BloodLib - timers (original: Timer.cpp).
//
// Timers are reference-counted event objects with a virtual HandleEvent(); they are managed by the
// daemon-wide TimerQueue, a timing wheel (resolution x buckets) plus a min-heap for longer delays.
#pragma once
#include "BloodLib.h"
#include "Thread.h"

namespace blood {

class Timer : public EventObject {
public:
    Timer();
    virtual ~Timer();

    // vtable +0x40: called by the queue when the timer fires.
    virtual void HandleEvent() = 0;

    u32 EventClass() override;                       // timer completion class
    bool HandleEvent(OVERLAPPED* ov, u32 bytes) override;

    void SetTime();                                  // sub_38DD0: stamps `time` with GetLocalTime()
    u64 GetTime() const { return dueTick_; }

    u64 dueTick_;            // absolute due time in ms (daemon tick)
    u32 dueTick;             // low dword used for heap comparison
    int index_;              // wheel bucket index / -1
    int bucket_;
    bool inHeap_;
    SYSTEMTIME time;
    void* callbackArg;
    void (*callback)(void*);
    u32 extra;

private:
    friend class TimerQueue;
    Timer* prev_;
    Timer* next_;
};

class TimerQueue {
public:
    TimerQueue();
    ~TimerQueue();

    bool Initialize(u32 resolutionMs, u32 bucketCount);   // sub_38400
    void Update();                                        // sub_384E0: one tick - fires due timers
    bool Add(u32 delayMs, Timer* timer);                  // sub_38680 (AddRefs the timer)
    bool Remove(Timer* timer);                            // sub_387A0 (Releases it)
    void Finalize();                                      // ~TimerQueue body: fires/releases pending timers

    u32 resolutionMs;
    u32 bucketCount;

private:
    TimerQueue(const TimerQueue&);
    TimerQueue& operator=(const TimerQueue&);
    void AppendToBucket(u32 idx, Timer* timer);
    void UnlinkFromBucket(u32 idx, Timer* timer);
    void HeapPush(Timer* timer);
    void HeapPop();
    Timer* DetachBucket(u32 idx);

    struct Impl;
    Impl* impl_;
};

// The daemon-wide timer queue (owned by Daemon.cpp; NULL before the daemon is initialised).
TimerQueue* DaemonTimers();

} // namespace blood
