#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

// Lossless, stateless encoding of an RXS3 header for paired LAN builds.
// No platform structs on the wire. Every packet can be decoded by itself,
// including after a loss or a reorder. Never compress guest data.
namespace rexglue_guide::lan_packet {
constexpr size_t Full = 54;
constexpr size_t Base = 36;
constexpr uint8_t Client = 1, OtherIp = 2, Clock = 4;
constexpr uint8_t Label = 0x90;
// A missing time and a reserved detail advertise support in an ordinary
// RXS3 clock tag. An older clock reader ignores a missing time.
constexpr uint8_t Offer[4] = {0xff,0xff,0xff,0xfe};
constexpr uint8_t Prefix[6] = {'R','X','L','V',0,9};

inline bool Tagged(const uint8_t* p, size_t size) {
  return size >= 4 && !std::memcmp(p,"C2V",3) && (p[3] & 0xf8) == Label;
}

// Input is one 54-byte header before the game payload is copied.
// Layout: tag, sequence, LAN IP, port + MAC, profile suffix, session ID,
// title port, optional different online IP, optional two clock fields.
inline size_t Pack(uint8_t* p) {
  if (std::memcmp(p,"RXS3",4) || std::memcmp(p+24,Prefix,6)) return Full;
  const bool client = !std::memcmp(p+36,"C2D1",4);
  if (!client && std::memcmp(p+36,"C2H1",4)) return Full;
  const bool other = std::memcmp(p+8,p+12,4) != 0;
  const bool clock = std::memcmp(p+40,Offer,4) != 0;
  uint8_t out[Base+8];
  std::memcpy(out,"C2V",3);
  out[3] = Label | (client ? Client : 0) | (other ? OtherIp : 0) | (clock ? Clock : 0);
  std::memcpy(out+4,p+4,8);
  std::memcpy(out+12,p+16,8);
  std::memcpy(out+20,p+30,6);
  std::memcpy(out+26,p+44,10);
  size_t size = Base;
  if (other) { std::memcpy(out+size,p+12,4); size += 4; }
  if (clock) { std::memcpy(out+size,p+40,4); size += 4; }
  std::memcpy(p,out,size);
  return size;
}

// Returns the offset of the original game payload in the received packet.
inline size_t Expand(const uint8_t* p, size_t size, uint8_t* out) {
  if (!Tagged(p,size)) return 0;
  const bool other = (p[3] & OtherIp) != 0, clock = (p[3] & Clock) != 0;
  const size_t header = Base + (other ? 4 : 0) + (clock ? 4 : 0);
  if (size < header) return 0;
  std::memcpy(out,"RXS3",4);
  std::memcpy(out+4,p+4,8);
  std::memcpy(out+12,p+(other ? Base : 8),4);
  std::memcpy(out+16,p+12,8);
  std::memcpy(out+24,Prefix,6);
  std::memcpy(out+30,p+20,6);
  std::memcpy(out+36,(p[3]&Client) ? "C2D1" : "C2H1",4);
  std::memcpy(out+40,clock ? p+header-4 : Offer,4);
  std::memcpy(out+44,p+26,10);
  return header;
}
}  // namespace rexglue_guide::lan_packet
