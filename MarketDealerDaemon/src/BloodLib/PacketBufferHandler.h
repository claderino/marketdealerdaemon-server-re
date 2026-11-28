// BloodLib - receive-side framing check (original: source\PacketBufferHandler.cpp, "TrustedPacketBufferHandler").
#pragma once
#include "BloodLib.h"

namespace blood {

class PacketBuffer;
class Session;

class TrustedPacketBufferHandler {
public:
    // Checks the packet that starts at `hdr` (first u16 = total length including itself) with
    // `avail` bytes received so far. Returns
    //   -1  invalid size (< 2 or > 4000): CRASH record + Assert_FailW
    //    0  incomplete: more bytes needed
    //   >0  the packet size; *out (if non-NULL) is set to the length word of the packet
    int Validate(Session* s, const u16* hdr, int avail, u16** out);
};

} // namespace blood
