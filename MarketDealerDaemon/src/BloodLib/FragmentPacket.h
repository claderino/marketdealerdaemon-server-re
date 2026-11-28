// BloodLib - large packets (original: ..\Packet\FragmentPacket.cpp).
//
// SEND SIDE - FragmentPacketSplitter. A logical message may need more than one 4000-byte buffer.
// Every buffer of such a message carries an 8-byte header written by the splitter:
//
//   byte offset :  0        2        4                     8
//                 +--------+--------+---------------------+----------------------+
//                 | u16 len| u16 cmd| u32 total_or_flag   | payload (len - 8)    |
//                 +--------+--------+---------------------+----------------------+
//                    ^        ^        ^                     ^ max 3992 bytes / fragment
//                    |        |        | > 0: total payload size of the WHOLE message (first fragment)
//                    |        |        | 0xFFFFFFFF: more fragments follow (MORE_DATA)
//                    |        |        | 0: final fragment (END_DATA)
//                    |        |        `- same command in every fragment
//                    |        `- fragment size, 8..4000, includes these 8 bytes
//
// A single-fragment message therefore looks like [len][cmd][total = len - 8][payload].
// That u32 is the leading 'i' of every large-reply format ("hi..."), which is why those formats
// are used with SetFormat(fmt, 2).
//
// RECEIVE SIDE - FragmentPacketConcatenater reassembles such messages (strips the 6 bytes
// after the length word and concatenates the payloads).
#pragma once
#include "BloodLib.h"

namespace blood {

class PacketBuffer;
struct Packet;

class FragmentPacketSplitter {
public:
    FragmentPacketSplitter();

    void SetCommand(u16 command) { command_ = command; }
    u16 GetCommand() const { return command_; }

    // Called by Packet_NewBuffer for every new buffer. `prevHeader` = previous buffer (NULL for the
    // first), `newHeader` = the fresh buffer (size word == 2). Writes cmd + MORE_DATA/first flag and
    // advances size by 6. Returns false (after a CRASH record) if command == 0 or an argument is NULL.
    bool AddBuffer(u16* prevHeader, u16* newHeader);       // sub_022A0
    // Called when the message is complete: adds the last payload to the total and marks the last
    // fragment END_DATA. `lastHeader` = the buffer that was written last.
    bool Finalize(u16* lastHeader);                        // sub_023C0
    void Clear();                                          // sub_02430: first = last = NULL
    void Reset();                                          // sub_02590: command = 0, total = 0, first = last = NULL

    u16 command_;            // +0x08
    u32* first_;             // +0x10 first fragment's flag word (accumulates the total payload)
    u32* last_;              // +0x18 last fragment's flag word

private:
    FragmentPacketSplitter(const FragmentPacketSplitter&);
    FragmentPacketSplitter& operator=(const FragmentPacketSplitter&);
};

class FragmentPacketConcatenater {
public:
    FragmentPacketConcatenater();
    ~FragmentPacketConcatenater();

    void Reset();                                           // sub_02590 / sub_2EE00
    // Appends one received fragment. `src` points at the fragment's command word (length word
    // excluded), `len` = fragment size - 2. Returns false on a protocol error.
    bool Add(const void* src, u16 len);                     // sub_2EE20
    bool Clone(const FragmentPacketConcatenater* src);      // sub_2EF30
    // Returns the number of header bytes to skip (6) or -1 (command mismatch / size overflow).
    int HeaderBytes(const u16* header, u16 len);            // sub_02810
    // Dispatch by the fragment's flag word; sets *complete when the whole message arrived.
    bool SessionAdd(PacketBuffer* fragment, bool* complete); // sub_25D0

    u8* write_;              // +0x08 read cursor into buffer_
    u32 size_;               // +0x10 accumulated payload size
    u8* buffer_;             // +0x18 reassembly buffer (starts at 4000 bytes, doubles)
    u32 capacity_;           // +0x20
    u16 command_;            // +0x60 command of the first fragment
    u32 total_;              // +0x64 declared total payload size

private:
    FragmentPacketConcatenater(const FragmentPacketConcatenater&);
    FragmentPacketConcatenater& operator=(const FragmentPacketConcatenater&);
};

// Makes `dst` an independent copy of `src` (used to hand a reassembled message to a job).
// Returns false if src has no buffer or dst already has one.   (sub_2770 CloneFrom / sub_2EF30 Clone)
bool FragmentPacket_Clone(FragmentPacketConcatenater* dst, const FragmentPacketConcatenater* src);

} // namespace blood
