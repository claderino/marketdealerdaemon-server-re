// BloodLib - format cursor driving the field engine over a Packet (original: PacketUtil.h + PacketUtil.cpp).
//
// A PacketUtil holds ONE format string and a cursor (index) into it. Callers compose a few
// characters at a time:
//
//     PacketUtil f;  f.SetFormat("hihqCihhchiqq;", 2);      // start after "hi" (written by the splitter)
//     Packet_NewBuffer(&pkt, &f);                           // fresh buffer, fragment header
//     Packet_ComposeAt(&pkt, &f, 2, (i32)wid, (u64)pcdbid);  // "hq"
//     f.BeginRepeat(&pkt);                                  // 'C': u16 count placeholder
//     for (each element) {
//         if (Packet_GetFree(&pkt) < kElemSize) Packet_NewBuffer(&pkt, &f);
//         Packet_ComposeAt(&pkt, &f, 8, ...);               // "ihhchiqq"
//         f.NextElement();                                  // count++ and rewind to the element's first char
//     }
//     f.EndRepeat();                                        // pop, skip to the character after ';'
//
// A repeat block may be nested (format "C..C..;;"); the nesting depth is limited to 3.
// Virtual methods = vtable PTR_FUN_...2870 of the original (slot offsets in comments).
#pragma once
#include "BloodLib.h"

namespace blood {

struct Packet;

class PacketUtil {
public:
    PacketUtil();
    virtual ~PacketUtil();

    virtual void Reset();                                     // +0x00 sub_02240
    virtual void SetFormat(const char* fmt, int startIndex);  // +0x08 sub_02110 (asserts 0 <= startIndex < strlen)
    virtual void AddIndex(int n);                             // +0x10 sub_02260
    virtual void SubIndex(int n);                             // +0x18 sub_02280
    virtual void AdjustCounts(Packet* p, void* oldEnd);       // +0x20 sub_2EC30 (sub-format bookkeeping; no-op when subTop < 0)
    virtual const char* CurrentFormat();                      // +0x28 sub_2EB90
    virtual int GetIndex();                                   // +0x30 sub_02230
    virtual void SkipRepeatBlock();                           // +0x38 sub_2ECC0

    void BeginRepeat(Packet* p);                              // sub_2E6F0
    void EndRepeat();                                         // sub_2E9C0
    // The statement the original compilers inlined after every element of a repeat block:
    //     cursor := startIndex[depth] + 1 ; (*countSlot[depth])++
    void NextElement();

    const char* format;          // +0x08
    int formatLen;               // +0x10 strlen(format)
    int index;                   // +0x14 cursor
    u16* countSlot[3];           // +0x18 address of the u16 count word of each active repeat
    int startIndex[3];           // +0x30 format index of the 'C' of each active repeat
    int depth;                   // +0x3c innermost repeat (-1 = none)
    struct SubFormat {           // +0x40, 0x20 bytes each: never used by this daemon (subTop stays -1)
        u8* countByte;
        u8* savedEnd;
        const char* fmt;
        int index;
    } sub[3];
    int subTop;                  // +0xa0 (-1 = none)

private:
    PacketUtil(const PacketUtil&);
    PacketUtil& operator=(const PacketUtil&);
};

} // namespace blood
