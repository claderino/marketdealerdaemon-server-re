// BloodLib - large packets (original: ..\Packet\FragmentPacket.cpp).
//
// SEND: FragmentPacketSplitter writes [size][cmd][total/flag] into every buffer of a chain.
// RECEIVE: FragmentPacketConcatenater strips those 6 bytes and joins the payloads.
#include <stdlib.h>
#include <string.h>

#include "FragmentPacket.h"
#include "PacketBuffer.h"

SOURCE_FILE("FragmentPacket.cpp");

namespace blood {

// The original logs and asserts with this file literal (not the SOURCE_FILE basename).
static const wchar_t* const kFile = L"..\\Packet\\FragmentPacket.cpp";

static void FragmentLog(int line, const wchar_t* msg) {
    LogWrite(LogError, kFile, line, msg, NULL, NULL);
}

static void FragmentAssert(int line, const wchar_t* msg) {
    // The original's AddBuffer/Finalize failures only raise an alert (Assert_FailW), not a fatal
    // assert; callers receive `false`.
    LogWrite(LogError, kFile, line, msg, NULL, NULL);
    Assert_FailW(kFile, line, msg, NULL, NULL);
}

// ---------------------------------------------------------------------------------------------
// FragmentPacketSplitter (sub_022A0 / sub_023C0 / sub_02430 / sub_02590)
// ---------------------------------------------------------------------------------------------
FragmentPacketSplitter::FragmentPacketSplitter()
    : command_(0), first_(NULL), last_(NULL) {}

bool FragmentPacketSplitter::AddBuffer(u16* prevHeader, u16* newHeader) {
    if (command_ == 0) {
        FragmentAssert(0x39, L"== CRASH == [fragment-packet-splitter], add buffer; command is null");
        return false;
    }
    if (!newHeader) {
        FragmentAssert(0x3f, L"== CRASH == [fragment-packet-splitter], add buffer; newHeader is null");
        return false;
    }

    last_ = reinterpret_cast<u32*>(reinterpret_cast<u8*>(newHeader) + *newHeader + 2);
    *reinterpret_cast<u16*>(reinterpret_cast<u8*>(newHeader) + *newHeader) = command_;
    *last_ = 0xFFFFFFFFu;                     // MORE_DATA until Finalize marks the last fragment
    *newHeader = static_cast<u16>(*newHeader + 6);

    if (!first_) {
        first_ = last_;
        *last_ = 0;                           // first fragment carries the running total
        return true;
    }
    if (!prevHeader) {
        FragmentAssert(0x51, L"== CRASH == [fragment-packet-splitter], add buffer; prev header is null");
        return false;
    }
    *first_ += static_cast<u32>(static_cast<i16>(*prevHeader) - 8);   // previous fragment's payload
    return true;
}

bool FragmentPacketSplitter::Finalize(u16* lastHeader) {
    if (command_ == 0 || !first_) {
        FragmentAssert(0x5f, L"== CRASH == [fragment-packet-splitter], finalize; command or total size is 0");
        return false;
    }
    *first_ += static_cast<u32>(static_cast<i16>(*lastHeader) - 8);
    u32* flag = last_;
    if (flag != first_) *flag = 0;            // END_DATA on the final fragment
    // NOTE: the original (sub_023C0) clears only the `first` pointer here; `last` keeps
    // pointing at the last fragment's flag word.
    first_ = NULL;
    return true;
}

void FragmentPacketSplitter::Clear() {
    first_ = NULL;
    last_ = NULL;
}

void FragmentPacketSplitter::Reset() {
    command_ = 0;
    first_ = NULL;
    last_ = NULL;
}

// ---------------------------------------------------------------------------------------------
// FragmentPacketConcatenater (sub_02590 / sub_02810 / sub_2EE20 / sub_2EF30 / sub_25D0)
// ---------------------------------------------------------------------------------------------
FragmentPacketConcatenater::FragmentPacketConcatenater()
    : write_(NULL), size_(0), buffer_(NULL), capacity_(0), command_(0), total_(0) {}

FragmentPacketConcatenater::~FragmentPacketConcatenater() {
    if (buffer_) free(buffer_);
}

void FragmentPacketConcatenater::Reset() {
    write_ = NULL;
    size_ = 0;
    command_ = 0;
    total_ = 0;
    // buffer_/capacity_ are kept for reuse (sub_02590 only clears the cursor and size).
}

int FragmentPacketConcatenater::HeaderBytes(const u16* header, u16 len) {
    if (command_ == 0) {
        command_ = *header;
        total_ = *reinterpret_cast<const u32*>(reinterpret_cast<const u8*>(header) + 2);
    }
    if (command_ != *header) return -1;
    i16 payload = static_cast<i16>(static_cast<u16>(len - 6));
    if (payload < 0) return -1;
    if (static_cast<i32>(total_) < static_cast<i32>(size_) + payload) return -1;
    return 6;
}

bool FragmentPacketConcatenater::Add(const void* src, u16 len) {
    if (!buffer_) {
        capacity_ = 4000;
        buffer_ = static_cast<u8*>(malloc(capacity_));
        if (!buffer_) return false;
    }
    if (write_ != buffer_) {
        write_ = buffer_;
        size_ = 0;
    }
    int skip = HeaderBytes(static_cast<const u16*>(src), len);
    if (skip < 0) return false;
    int n = static_cast<int>(len) - skip;
    if (static_cast<int>(capacity_) - static_cast<int>(size_) < n) {
        while (static_cast<int>(capacity_) - static_cast<int>(size_) < n) capacity_ *= 2;
        u8* grown = static_cast<u8*>(realloc(buffer_, capacity_));
        if (!grown) return false;
        buffer_ = grown;
        write_ = buffer_;
    }
    memmove(buffer_ + size_, static_cast<const u8*>(src) + skip, static_cast<size_t>(n));
    size_ += static_cast<u32>(n);
    return true;
}

bool FragmentPacketConcatenater::Clone(const FragmentPacketConcatenater* src) {
    if (!src) CRASH(0x1b2, L"== CRASH == ASSERT CRASH", NULL, NULL);
    if (!src->buffer_) CRASH(0x1b3, L"== CRASH == ASSERT CRASH", NULL, NULL);
    if (buffer_) CRASH(0x1b4, L"== CRASH == ASSERT CRASH", NULL, NULL);
    capacity_ = src->size_;
    u8* copy = static_cast<u8*>(malloc(src->size_ ? src->size_ : 1));
    if (!copy) return false;
    if (src->size_) memmove(copy, src->buffer_, src->size_);
    buffer_ = copy;
    write_ = buffer_;
    size_ = src->size_;
    return true;
}

bool FragmentPacketConcatenater::SessionAdd(PacketBuffer* fragment, bool* complete) {
    if (complete) *complete = false;
    if (!fragment) return false;
    u16* header = &fragment->size;
    i32 flag = *reinterpret_cast<i32*>(header + 2);
    u16 len = static_cast<u16>(*header - 2);
    u16* body = header + 1;                    // command word onwards

    if (flag == 0) {                           // END_DATA
        if (!Add(body, len)) {
            FragmentLog(0xac, L"FragmentPacketConcatenater::Add() failed, END_DATA");
            return false;
        }
        if (size_ != total_) {
            FragmentLog(0xb0, L"FragmentPacketConcatenater::Add() failed, Size != total");
            return false;
        }
    } else if (flag == -1) {                   // MORE_DATA
        if (size_ == 0) {
            FragmentLog(0xb8, L"FragmentPacketConcatenater::Add() failed, Size = 0");
            return false;
        }
        if (!Add(body, len)) {
            FragmentLog(0xbc, L"FragmentPacketConcatenater::Add() failed, MORE_DATA");
            return false;
        }
    } else if (flag < 0) {
        FragmentLog(0xd2, L"FragmentPacketConcatenater::Add() failed, total < 0");
        return false;
    } else {                                   // FIRST: flag == declared total payload
        if (static_cast<u16>(static_cast<u16>(*header - 2) - 6) != static_cast<u16>(flag) || size_ != 0) {
            if (!Add(body, len)) {
                FragmentLog(0xcc, L"FragmentPacketConcatenater::Add() failed, FIRST");
                return false;
            }
        } else {
            // Single fragment: zero-copy path (the payload stays in the received buffer).
            int skip = HeaderBytes(body, len);
            if (skip > 0x7fff) {
                FragmentLog(0xc4, L"FragmentPacketConcatenater::Add() failed, add failed");
                return false;
            }
            write_ = reinterpret_cast<u8*>(body) + skip;
            size_ = static_cast<u32>(static_cast<int>(len) - skip);
        }
    }
    if (complete) *complete = true;
    return true;
}

bool FragmentPacket_Clone(FragmentPacketConcatenater* dst, const FragmentPacketConcatenater* src) {
    if (!src) CRASH(0xdb, L"== CRASH == ASSERT CRASH", NULL, NULL);
    if (!src->buffer_) CRASH(0x1b2, L"== CRASH == ASSERT CRASH", NULL, NULL);
    if (dst->buffer_) CRASH(0x1b3, L"== CRASH == ASSERT CRASH", NULL, NULL);
    if (!dst->Clone(src)) return false;
    dst->command_ = src->command_;
    dst->total_ = src->total_;
    return true;
}

} // namespace blood
