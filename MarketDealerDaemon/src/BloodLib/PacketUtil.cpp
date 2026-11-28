// BloodLib - format cursor driving the field engine (original: source\PacketUtil.cpp,
// PacketUtil.h).  The cursor is shared with the pre-verified field engine in PacketFormat.cpp.
#include <string.h>

#include "Packet.h"
#include "PacketUtil.h"

SOURCE_FILE("PacketUtil.cpp");

namespace blood {

PacketUtil::PacketUtil() {
    format = NULL;
    formatLen = 0;
    index = 0;
    for (int i = 0; i < 3; ++i) {
        countSlot[i] = NULL;
        startIndex[i] = 0;
        sub[i].countByte = NULL;
        sub[i].savedEnd = NULL;
        sub[i].fmt = NULL;
        sub[i].index = 0;
    }
    depth = -1;
    subTop = -1;
}

PacketUtil::~PacketUtil() {}

void PacketUtil::Reset() {
    // sub_02240: index = 0, depth = -1, subTop = -1 (the stacks themselves are untouched).
    index = 0;
    depth = -1;
    subTop = -1;
}

void PacketUtil::SetFormat(const char* fmt, int startIndex) {
    if (!fmt || startIndex < 0) CRASH(0x34, L"== CRASH == ASSERT CRASH", NULL, NULL);
    format = fmt;
    formatLen = static_cast<int>(strlen(fmt));
    index = startIndex;
    if (formatLen <= startIndex) CRASH(0x38, L"== CRASH == ASSERT CRASH", NULL, NULL);
}

void PacketUtil::AddIndex(int n) {
    if (subTop < 0) index += n;
    else sub[subTop].index += n;
}

void PacketUtil::SubIndex(int n) {
    if (subTop < 0) index -= n;
    else sub[subTop].index -= n;
}

void PacketUtil::AdjustCounts(Packet* p, void* oldEnd) {
    // sub_2EC30: patch one byte per active sub-format with the low byte of the old end
    // pointer, then remember the new end.  No-op for this daemon (subTop stays -1).
    if (subTop < 0) return;
    unsigned char low = static_cast<unsigned char>(reinterpret_cast<uintptr_t>(oldEnd));
    for (int i = 0; i <= subTop; ++i) {
        SubFormat& e = sub[i];
        if (e.countByte) {
            signed char delta = static_cast<signed char>(
                low - static_cast<unsigned char>(reinterpret_cast<uintptr_t>(e.savedEnd)));
            *e.countByte = static_cast<u8>(static_cast<unsigned char>(*e.countByte + delta));
        }
        e.savedEnd = Packet_GetEnd(p);
    }
}

const char* PacketUtil::CurrentFormat() {
    if (subTop < 0) return format + index;
    if (!sub[subTop].fmt) CRASH(0x90, L"== CRASH == ASSERT CRASH", NULL, NULL);
    return sub[subTop].fmt + sub[subTop].index;
}

int PacketUtil::GetIndex() {
    return index;
}

void PacketUtil::SkipRepeatBlock() {
    // sub_2ECC0: from the character after the active 'C', skip to just past the matching ';'
    // (nesting-aware).  The active format may be a sub-format.
    const char* fmt = NULL;
    int* idx = NULL;
    if (subTop < 0) {
        fmt = format;
        idx = &index;
    } else {
        fmt = sub[subTop].fmt;
        idx = &sub[subTop].index;
    }
    if (!fmt || *idx < 1 || fmt[*idx - 1] != 'C') {
        CRASH(0xd7, L"== CRASH == ASSERT CRASH", NULL, NULL);
    }
    const char* p = fmt + *idx;
    int nesting = 1;
    while (true) {
        char c = *p;
        if (c == 0) CRASH(0xdb, L"== CRASH == ASSERT CRASH", NULL, NULL);
        if (c == 'C') ++nesting;
        else if (c == ';') --nesting;
        ++*idx;
        ++p;
        if (nesting <= 0) break;
    }
}

void PacketUtil::BeginRepeat(Packet* p) {
    int d = ++depth;
    if (!p) {
        LOG(0, 0x31, L"[packet], packet is null pointer", L"packet", L"BeginRepeat");
        CRASH(0x32, L"== CRASH == ASSERT CRASH", NULL, NULL);
        return;
    }
    u16* wp = p->current ? &p->current->size : NULL;
    int freeBytes = wp ? kMaxPacketSize - *wp : 0;
    if (static_cast<u16>(freeBytes) < 2) {
        LOG(0, 0x36, L"[packet], not enough free size in packet, free size:%d, format:%s",
            L"packet", L"BeginRepeat", freeBytes, L"");
        CRASH(0x37, L"== CRASH == ASSERT CRASH", NULL, NULL);
        return;
    }
    if (d > 2) {
        // Non-fatal in the original: the repeat is simply ignored.
        LOG(0, 0x3b, L"[packet], too many nested Repeat Format, current depth:%d, format:%s",
            L"packet", L"BeginRepeat", d, L"");
        return;
    }

    if (subTop < 0) {
        if (!format || format[index] != 'C') {
            LOG(0, 0x3f,
                L"[packet], invalid PushRepeatCount call when format is not 'C', format:%s, index:%d",
                L"packet", L"BeginRepeat", L"", index);
            CRASH(0x40, L"== CRASH == ASSERT CRASH", NULL, NULL);
            return;
        }
    } else {
        SubFormat& e = sub[subTop];
        if (!e.fmt || e.fmt[e.index] != 'C') {
            LOG(0, 0x45,
                L"[packet], invalid PushRepeatCount call when inner format is not 'C', format:%s, index:%d, innerFormat:%s, innerIndex:%d",
                L"packet", L"BeginRepeat", L"", index, L"", e.index);
            CRASH(0x46, L"== CRASH == ASSERT CRASH", NULL, NULL);
            return;
        }
    }

    countSlot[d] = reinterpret_cast<u16*>(reinterpret_cast<u8*>(wp) + *wp);
    if (subTop < 0) {
        startIndex[d] = index;
        ++index;                                    // step over 'C'
    } else {
        startIndex[d] = sub[subTop].index;
        ++sub[subTop].index;
    }
    *countSlot[d] = 0;
    Packet_Advance(p, 2);
}

void PacketUtil::EndRepeat() {
    int d = depth;
    if (d < 0) {
        LOG(0, 0x59, L"[packet], invalid pop opertion , top:%d", L"packet", L"EndRepeat", d);
        CRASH(0x5a, L"== CRASH == ASSERT CRASH", NULL, NULL);
        return;
    }
    if (subTop < 0) {
        if (!format || format[startIndex[d]] != 'C') {
            LOG(0, 0x5e,
                L"[packet], invalid pop repeat operation when format's start[top] is not 'C', format:%s, top:%d, start[top]:%d",
                L"packet", L"EndRepeat", L"", d, startIndex[d]);
            CRASH(0x5f, L"== CRASH == ASSERT CRASH", NULL, NULL);
            return;
        }
    } else {
        if (!sub[subTop].fmt || sub[subTop].fmt[startIndex[d]] != 'C') {
            LOG(0, 0x63,
                L"[packet], invalid pop repeat operation when sub format's start[top] is not 'C', format:%s, subformat:%s, top:%d, start[top]:%d",
                L"packet", L"EndRepeat", L"", L"", d, startIndex[d]);
            CRASH(0x64, L"== CRASH == ASSERT CRASH", NULL, NULL);
            return;
        }
    }
    countSlot[d] = NULL;
    --depth;
    SkipRepeatBlock();
}

void PacketUtil::NextElement() {
    // The original compilers inlined this after every element of a repeat block.
    int d = depth;
    if (d < 0) return;
    int i = startIndex[d] + 1;
    if (subTop < 0) index = i;
    else sub[subTop].index = i;
    if (countSlot[d]) ++*countSlot[d];
}

} // namespace blood
