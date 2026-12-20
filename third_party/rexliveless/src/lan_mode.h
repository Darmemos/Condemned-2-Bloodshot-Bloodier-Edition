#pragma once
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>

namespace rexglue_guide::lan_mode {
inline bool Flag(const char* key) {
  const char* value = std::getenv(key);
  return value && std::string_view(value) == "1";
}
inline bool Hub() { static const bool hub = Flag("C2_PRIVATE_HUB"); return hub; }
inline bool Picker() { return Hub() || Flag("C2_LAN_PICKER"); }

// Host byte order. The invite pilot has a dedicated, split-tunnel /24.
constexpr bool Allowed(uint32_t ip, bool hub) {
  if (hub) return (ip >> 8) == 0x0a4d2a && (ip & 255) > 1 && (ip & 255) < 255;
  return ip >> 24 == 10 || ip >> 20 == 0xac1 || ip >> 16 == 0xc0a8 || ip == 0x7f000001;
}
inline bool Parse(std::string_view text, std::string& host, uint16_t& port, bool hub) {
  if (text.empty() || text.size() > 21) return false;
  if (hub && text != "10.77.42.1" && text != "10.77.42.1:51428") return false;
  auto number = [](std::string_view part, unsigned limit, unsigned& out) {
    if (part.empty() || (part.size() > 1 && part[0] == '0')) return false;
    auto end = part.data() + part.size();
    auto result = std::from_chars(part.data(), end, out);
    return result.ec == std::errc{} && result.ptr == end && out <= limit;
  };
  unsigned p = 51428;
  auto colon = text.find(':');
  if (colon != text.npos && (!number(text.substr(colon + 1), 65535, p) || !p)) return false;
  auto address = text.substr(0, colon);
  auto rest = address;
  uint32_t ip = 0;
  for (int i = 0; i < 4; ++i) {
    auto dot = rest.find('.');
    unsigned octet = 0;
    if ((dot == rest.npos) != (i == 3) || !number(rest.substr(0, dot), 255, octet)) return false;
    ip = (ip << 8) | octet;
    if (i < 3) rest.remove_prefix(dot + 1);
  }
  if (!Allowed(ip, false)) return false;
  host = std::string(address);
  port = static_cast<uint16_t>(p);
  return true;
}
}  // namespace rexglue_guide::lan_mode
