// BloodLib - packet field engine (original: Program\Server\BloodLib\source\PacketBuffer.cpp).
//
// Packets are described by ASCII format strings; every character is one field, little-endian:
//
//   c  Q            1 byte        u8
//   h  E  U  C  u   2 bytes       u16            (C = repeat count / u16; u = undocumented alias)
//   i  d            4 bytes       u32
//   f               4 bytes       float (compose takes a double)
//   q               8 bytes       u64
//   o               16 bytes      raw 128-bit value (argument: pointer to it)
//   s               u16 count + UTF-16LE    compose: (const wchar_t* NUL-terminated)
//                                             decompose: (wchar_t* buf, unsigned short cap) cap >= count+1
//   b  K            u16 count + bytes       compose: (const void* data, int len)
//                                             decompose: (void* buf, short* lenInOut) *lenInOut >= count
//   P               u8 type, u16 id, u16 count, bytes   ("property")
//                                             compose: (int type, int id, const void* data, int len)
//                                             decompose: (u8* type, u16* id, void* buf, short* capInOut)
//   ;               block end (no field; 'C' itself is written by PacketUtil::BeginRepeat)
//
// Argument passing (MSVC x64 varargs): every argument occupies one 8-byte slot, so pass
//   c/Q/h/E/U/C/u/i/d as int, f as double, q as u64 (cast explicitly: (u64)value),
//   o as a pointer to 16 bytes, s as (wchar_t*) / (buf, cap), b/K as (ptr, len) / (buf, short*).
//
// Compose returns the number of bytes written, Decompose the number of bytes read (u16); 0 = error.
#pragma once
#include <stdarg.h>
#include <stdint.h>

namespace blood {

unsigned short ComposeFormat(void* dest, int size, const char* fmt, int len /*0 = strlen*/, ...);
unsigned short ComposeFormatV(void* dest, int size, const char* fmt, int len, va_list ap);
unsigned short DecomposeFormat(const void* src, int size, const char* fmt, ...);
unsigned short DecomposeFormatV(const void* src, int size, const char* fmt, va_list ap);

} // namespace blood
