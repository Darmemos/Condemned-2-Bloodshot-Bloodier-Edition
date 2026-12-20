#pragma once
#include "lan_packet.h"

// LAN-only display synchronization. No game payload, server clock, physics,
// session descriptor or guest address is modified. The peer wrapper has eight
// zero bytes after RXLV + XUID. Clients opt in, hosts respond only to them.
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string_view>

namespace rexglue_guide::lan_clock {
using Kid = std::array<uint8_t, 8>;
using Stamp = std::chrono::steady_clock::time_point;
constexpr uint16_t None = 0xffff;
constexpr auto Fresh = std::chrono::milliseconds(650);

inline bool Enabled() {
  static const bool enabled = [] {
    const char* flag = std::getenv("C2_LAN_CLOCK");
    return flag && std::strcmp(flag, "1") == 0;
  }();
  return enabled;
}

inline bool CompactEnabled() {
  static const bool enabled = [] {
    const char* flag = std::getenv("C2_LAN_COMPACT");
    return !flag || std::strcmp(flag, "0") != 0;
  }();
  return enabled;
}

inline uint16_t Parse(std::string_view s) {
  if (s.size() < 4 || s.size() > 6 || s[s.size()-3] != ':') return None;
  unsigned minutes = 0;
  for (size_t i = 0; i < s.size(); ++i) {
    if (i == s.size()-3) continue;
    if (s[i] < '0' || s[i] > '9') return None;
    if (i < s.size()-3) minutes = minutes * 10 + unsigned(s[i]-'0');
  }
  const unsigned seconds = 10 * (s[s.size()-2]-'0') + (s.back()-'0');
  return seconds < 60 ? uint16_t(minutes * 60 + seconds) : None;
}

struct Reading {
  bool host = false;
  uint16_t remote = None, reported = None, target = None;
  int age_ms = -1;
  unsigned peers = 0;
};

class DisplayClock {
  struct Sample {
    uint64_t xuid = 0;
    Stamp at{};
    uint32_t seq = 0;
    uint16_t value = None, detail = None;
    bool compact = false;
  };
  mutable std::mutex mutex_;
  Kid id_{};
  uint64_t owner_ = 0, host_ = 0;
  Sample local_{};
  std::array<Sample, 8> peers_{};

  static uint16_t Read(const uint8_t* p) { return uint16_t((p[0] << 8) | p[1]); }
  static void Put(uint8_t* p, uint16_t n) { p[0] = uint8_t(n >> 8); p[1] = uint8_t(n); }
  static bool Recent(const Sample& s, Stamp now) { return s.xuid && now >= s.at && now - s.at <= Fresh; }

 public:
  void Reset(Kid id = {}, uint64_t owner = 0, uint64_t host = 0) {
    std::lock_guard lock(mutex_);
    id_ = id;
    owner_ = owner;
    host_ = host;
    local_ = {};
    peers_ = {};
  }

  static bool Tagged(const uint8_t* p) {
    return std::memcmp(p, "C2D1", 4) == 0 || std::memcmp(p, "C2H1", 4) == 0;
  }

  // A restarted client has a new random packet sequence, even when its
  // profile and the host's session key are unchanged.
  void ForgetPeer(uint64_t peer) {
    std::lock_guard lock(mutex_);
    for (auto& s : peers_) if (s.xuid == peer) s = {};
  }

  bool Write(uint8_t* dst, const Kid& id, uint64_t owner, uint64_t peer, Stamp now,
             bool* compact = nullptr) const {
    std::lock_guard lock(mutex_);
    if (compact) *compact = false;
    if (!peer || !owner || !host_ || owner != owner_ || peer == owner_ || id != id_ || id == Kid{}) return false;
    const bool host = host_ == owner_;
    if (!host && peer != host_) return false;
    const Sample* partner = nullptr;
    for (const auto& s : peers_) if (s.xuid == peer && Recent(s, now)) partner = &s;
    if (host && !partner) return false;
    std::memcpy(dst, host ? "C2H1" : "C2D1", 4);
    const bool fresh = Recent(local_, now);
    Put(dst + 4, fresh ? local_.value : None);
    Put(dst + 6, fresh ? local_.detail : None);
    if (CompactEnabled()) {
      if (!fresh) std::memcpy(dst + 4,lan_packet::Offer,4);
      if (compact && partner) *compact = partner->compact;
    }
    return true;
  }

  bool Receive(const uint8_t* src, const Kid& id, uint64_t peer, uint32_t sequence, Stamp now,
               bool packed = false) {
    std::lock_guard lock(mutex_);
    if (!host_ || !owner_ || !peer || peer == owner_ || id != id_ || id == Kid{}) return false;
    const bool host = owner_ == host_;
    if ((!host && peer != host_) || std::memcmp(src, host ? "C2D1" : "C2H1", 4)) return false;
    Sample* slot = nullptr;
    for (auto& s : peers_) {
      if (s.xuid == peer) {
        const uint32_t delta = sequence - s.seq;
        if (!delta || delta >= 0x80000000u) return false;
        slot = &s;
        break;
      }
      if (!slot && !Recent(s, now)) slot = &s;
    }
    if (!slot) return false;
    const bool offer = !std::memcmp(src + 4,lan_packet::Offer,4);
    const auto value = Read(src + 4);
    const bool compact = packed || offer ||
        (value != None && slot->xuid == peer && slot->compact && Recent(*slot, now));
    *slot = {peer, now, sequence, value, offer ? None : Read(src + 6), compact};
    return true;
  }

  Reading Observe(uint16_t raw, uint16_t phase, Stamp now) {
    std::lock_guard lock(mutex_);
    Reading r;
    r.target = raw;
    if (!owner_ || !host_) return r;
    r.host = owner_ == host_;
    for (const auto& s : peers_) {
      if (!Recent(s, now)) continue;
      ++r.peers;
      // Host diagnostics prefer the greatest visible discrepancy.
      if (r.host && r.remote != None && (s.value == None ||
          std::abs(int(s.value)-raw) <= std::abs(int(r.remote)-raw))) continue;
      r.remote = s.value;
      r.reported = s.detail;
      r.age_ms = int(std::chrono::duration_cast<std::chrono::milliseconds>(now - s.at).count());
      if (!r.host && raw != None && s.value != None && phase != None && phase == s.detail &&
          std::abs(int(raw) - s.value) <= 5) r.target = s.value;
    }
    local_ = {owner_, now, 0, raw, r.host ? phase : raw};
    return r;
  }

  void Painted(uint16_t raw, uint16_t shown, Stamp at) {
    std::lock_guard lock(mutex_);
    if (owner_ != host_ && local_.value == raw && local_.at == at) local_.detail = shown;
  }
};

inline DisplayClock display;
}  // namespace rexglue_guide::lan_clock
