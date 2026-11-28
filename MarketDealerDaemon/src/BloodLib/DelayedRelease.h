// BloodLib - deferred release of reference-counted objects (original: DelayedRelease.cpp).
//
// Objects that must outlive the completion callback they are used in are released later:
// (callback, ref1, ref2, ref3) with a deadline is queued; Flush() detaches the expired nodes and
// hands them to an IOCP job that calls callback(ref1, ref2) and drops the references. If the post
// fails the nodes are drained inline.
#pragma once
#include "BloodLib.h"

namespace blood {

typedef void (*DelayedReleaseCallback)(RefCntObject* ref1, RefCntObject* ref2);

class DelayedRelease {
public:
    DelayedRelease();
    ~DelayedRelease();

    // sub_34EF0. Takes one reference on each non-NULL object.
    bool Enqueue(u64 deadlineTick, DelayedReleaseCallback callback, RefCntObject* ref1, RefCntObject* ref2,
                 RefCntObject* ref3 = NULL);
    void Flush(u64 nowTick);       // sub_35020
    void FlushAll();               // sub_35180

private:
    DelayedRelease(const DelayedRelease&);
    DelayedRelease& operator=(const DelayedRelease&);
    struct Impl;
    Impl* impl_;
};

// The daemon-wide queue (owned by Daemon.cpp).
DelayedRelease& TheDelayedRelease();

} // namespace blood
