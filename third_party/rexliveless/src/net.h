#pragma once
// Sockets and XNet for titles (net.cpp). Exposed to the rest of the Guide for
// LIVE sessions, the relay and the title server.

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace rexglue_guide::net {

// XNADDR as titles see it (36 bytes in guest memory). Addresses are in
// network byte order as stored; port_online is a host-order number.
struct XnAddr {
  uint32_t ina = 0;
  uint32_t ina_online = 0;
  uint16_t port_online = 0;
  uint8_t enet[6] = {};
  uint8_t online[20] = {};

  void Read(const uint8_t* guest);
  void Write(uint8_t* guest) const;
  bool SameMachine(const XnAddr& o) const;  // same instance, by enet + port
  uint64_t Xuid() const;                    // RexLiveless account carried in online[], or 0
};

XnAddr LocalXnAddr();

// Optional aggregate counters only. No packet contents or peer identifiers.
struct TrafficSample {
  uint64_t tx = 0, rx = 0, tx_bytes = 0, rx_bytes = 0;
  uint64_t compact_tx = 0, compact_rx = 0, saved_tx_bytes = 0, saved_rx_bytes = 0;
  uint64_t relay_tx = 0, relay_rx = 0, duplicates = 0, truncated = 0;
  uint64_t tx_fail = 0, rx_fail = 0, resets = 0;
  uint64_t joins = 0, join_fail = 0, leaves = 0, leave_fail = 0;
  int64_t max_rx_gap_ms = 0, since_rx_ms = -1;
};
void SetTrafficTracing(bool enabled);
TrafficSample TakeTrafficSample(bool reset_gap = false);
uint32_t RecordMembership(bool join, uint32_t result);

// Port offset of this instance (System Link ports + offset). Automatic slot
// 0, 10, ... 70 so copies on one PC don't collide.
uint16_t PortOffset();

}  // namespace rexglue_guide::net

struct PPCContext;
namespace rexglue_guide::net {
// Existing offline/LAN sockets stay in the SDK; only authenticated sessions create LIVE sockets.
bool UsesReplacement(std::string_view name, PPCContext& ctx);
void GuestError(uint32_t error);
void Shutdown();
}
