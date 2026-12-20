// Production guest/session/network ABI against a real loopback mock HTTP service.
// The small UDP admission protocol below is a fixture, not Condemned 2 gameplay.
#define C2_FIXTURE_REAL_HTTP
#include "rexliveless_guest_fixture.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string_view>
#include <nlohmann/json.hpp>
#include "live_sessions.h"
#include "lan_clock.h"
#include "app/app.h"

// Exercise the same per-frame policy as the Windows and Linux runtimes.
namespace app {
Settings& Get() { static Settings settings; return settings; }
const GameInfo kGame{.network_session_active = sessions::HasActiveSession};
}
namespace {
using json = nlohmann::json;
constexpr uint32_t object = 0x9000, message_buffer = 0x2000, session_info = 0x3000,
    attributes = 0x3400, search_output = 0x5000, search_size = 8 * 1326 + 8,
    address = 0x8000, remote_address = 0x8010, from_length = 0x8020, token_output = 0x8030,
    send_buffer = 0x8100, receive_buffer = 0x8200;
constexpr uint64_t host_xuid = 0x0009000000001001, joiner_xuid = 0x0009000000001002,
    third_xuid = 0x0009000000001003;
// sub_8269BD40 uses procedure 0, no properties, contexts 800A/800B and optional 1.
constexpr uint32_t match_context = 0x800A, game_context = 0x800B, game_mode = 0, map_value = 7;
http::Endpoint endpoint;
Backend* account = nullptr;
const auto begin = std::chrono::steady_clock::now();

void Require(bool condition, const char* phase) {
  if (!condition) throw std::runtime_error(phase);
}
void Equal(uint32_t result, uint32_t expected, const char* phase) {
  if (result != expected) {
    char error[256]; std::snprintf(error, sizeof(error), "%s: result=%08X expected=%08X", phase, result, expected);
    throw std::runtime_error(error);
  }
}
void Tick() {
  if (account) account->Update(std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count());
}
json Control(const std::string& path, const json& body = json::object()) {
  const auto response = http::Request(endpoint, "POST", path, body.dump(), "", "application/json", 3000);
  Require(response.status == 200, "fixture control request");
  return json::parse(response.body);
}
void Event(const std::string& name) {
  std::printf("PHASE %s\n", name.c_str()); std::fflush(stdout);
  Control("/fixture/event", {{"name", name}});
}
uint32_t Message(uint32_t id, uint32_t size, uint32_t overlapped = 0) {
  return Invoke(0x1F7, {0xFB, id, overlapped, message_buffer, size});
}
void SetAttributes() {
  for (uint32_t type : {1u, 5u, 2u}) {
    Fill(At(message_buffer), 0, 32);
    Store32(At(message_buffer + 16), (type << 28) | 0x1234);
    Store32(At(message_buffer + 20), type == 2 ? 8 : 4);
    Store32(At(message_buffer + 24), attributes);
    Store64(At(attributes), 0x3F80000000000000ULL);
    Equal(Message(0xB0007, 28), 0, "advertise property");
  }
  for (const auto& [id, value] : {std::pair{match_context, 1u}, std::pair{game_context, game_mode}, std::pair{1u, map_value}}) {
    Fill(At(message_buffer), 0, 32);
    Store32(At(message_buffer + 16), id); Store32(At(message_buffer + 20), value);
    Equal(Message(0xB0006, 24), 0, "advertise title context");
  }
}
void Create(bool host) {
  Require(app::PauseOnFocusLoss(), "sign-in alone must not disable focus pause");
  Fill(At(message_buffer), 0, 32);
  Store32(At(message_buffer), object); Store32(At(message_buffer + 4), host ? 3 : 2);
  Store32(At(message_buffer + 8), 2); Store32(At(message_buffer + 20), session_info);
  Store32(At(message_buffer + 24), 0x3100);
  Equal(Message(0xB0010, 28), 0, host ? "create host" : "create joiner");
  Require(!app::PauseOnFocusLoss(), "host and joiner must keep running in background");
}
uint32_t Member(uint64_t xuid, bool join, bool local = false) {
  Fill(At(message_buffer), 0, 20); Store32(At(message_buffer), object);
  Store32(At(message_buffer + 4), 1);
  Store32(At(message_buffer + (local ? 12 : 8)), attributes);
  if (local) Store32(At(attributes), 0); else Store64(At(attributes), xuid);
  Store32(At(attributes + 8), 0); Store32(At(message_buffer + 16), attributes + 8);
  return Message(join ? 0xB0012 : 0xB0013, join ? 20 : 16);
}
void Delete() {
  Store32(At(message_buffer), object); Equal(Message(0xB0011, 4), 0, "delete session");
  Require(app::PauseOnFocusLoss(), "restore normal focus behavior after leaving");
}
uint32_t Search(uint32_t mode = game_mode, uint32_t size = search_size, uint32_t expected = 0, uint32_t map = 0,
                uint32_t type = 0, uint64_t value = 0, uint32_t maximum = 8) {
  Fill(At(message_buffer), 0, 32); Fill(At(attributes), 0, 0x40);
  Store32(At(message_buffer), 0); Store32(At(message_buffer + 8), maximum);
  Store16(At(message_buffer + 14), map ? 3 : 2);
  Store32(At(message_buffer + 20), attributes);
  Store32(At(message_buffer + 24), size); Store32(At(message_buffer + 28), search_output);
  Store32(At(attributes), match_context); Store32(At(attributes + 4), 1);
  Store32(At(attributes + 8), game_context); Store32(At(attributes + 12), mode);
  Store32(At(attributes + 16), 1); Store32(At(attributes + 20), map);
  if (type) {
    Store16(At(message_buffer + 12), 1);
    Store32(At(message_buffer + 16), attributes + 24);
    Store32(At(attributes + 24), (type << 28) | 0x1234);
    At(attributes + 32)[0] = uint8_t(type);
    Store64(At(attributes + 40), value);
  }
  // The game's sub_8269BD40 passes its XOVERLAPPED after the local size query.
  Equal(Message(0xB0016, 32, 0x4100), 997, "title B0016 overlapped session search");
  Equal(Load32(At(0x4100)), expected & 0xFFFFu, "search completion status");
  Equal(Load32(At(0x4118)), expected, "search extended error");
  Require(event_state == 1, "search completion event signaled");
  return expected ? 0 : Load32(At(search_output));
}
uint32_t OpenSocket() {
  const uint32_t extra = Invoke(3, {0, 2, 2, 17});
  Fill(At(address), 0, 16); Store16(At(address), 2); Store16(At(address + 2), 1002);
  Equal(Invoke(0xB, {0, extra, address, 16}), 0, "selected slot includes UDP 1002");
  Equal(Invoke(4, {0, extra}), 0, "close third socket");
  const uint32_t socket = Invoke(3, {0, 2, 2, 17}); Require(socket != 0xFFFFFFFF, "create UDP socket");
  Fill(At(address), 0, 16); Store16(At(address), 2); Store16(At(address + 2), 1001);
  Equal(Invoke(0xB, {0, socket, address, 16}), 0, "bind title port 1001");
  Store32(At(attributes), 1); Equal(Invoke(6, {0, socket, 0x8004667E, attributes}), 0, "nonblocking UDP");
  return socket;
}
void Send(uint32_t socket, uint32_t destination, const std::string& packet) {
  Copy(At(send_buffer), packet.data(), packet.size());
  Equal(Invoke(0x18, {0, socket, send_buffer, uint32_t(packet.size()), 0, destination, 16}),
        uint32_t(packet.size()), "send peer datagram");
}
std::string Receive(uint32_t socket, std::chrono::milliseconds timeout = std::chrono::seconds(10)) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < deadline) {
    Tick(); Store32(At(from_length), 16);
    const uint32_t count = Invoke(0x14, {0, socket, receive_buffer, 512, 0, remote_address, from_length});
    if (count != 0xFFFFFFFF && count) return std::string(reinterpret_cast<char*>(At(receive_buffer)), count);
    if (count == 0xFFFFFFFF) Equal(Invoke(0x1B, {}), 10035, "receive would-block");
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  throw std::runtime_error("peer UDP timeout");
}
void Exchange(uint32_t socket, const std::string& request, const std::string& expected) {
  Send(socket, address, request); Require(Receive(socket) == expected, "peer response payload");
}

// Optional, loopback-only probes on the rejoined socket. Impair the fixture's
// sends in each direction, never the system network or admission messages.
void TestDegradedLink(uint32_t socket, bool host) {
  const char* enabled = std::getenv("C2_UDP_IMPAIR");
  if (!enabled || std::string_view(enabled) != "1") return;
  using namespace std::chrono;
  using Clock = steady_clock;
  // Coarse Windows sleeps can add multiple scheduler ticks per exchange.
  // Use a private timer for the fixture without changing the system timer.
#ifdef _WIN32
  struct PollTimer {
    HANDLE handle = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                           TIMER_MODIFY_STATE | SYNCHRONIZE);
    ~PollTimer() { if (handle) CloseHandle(handle); }
  } timer;
#endif
  auto wait_for_packet = [&] {
#ifdef _WIN32
    LARGE_INTEGER due{};
    due.QuadPart = -5000; // 0.5 ms in 100 ns units
    if (timer.handle && SetWaitableTimer(timer.handle, &due, 0, nullptr, nullptr, FALSE)) {
      Require(WaitForSingleObject(timer.handle, 1000) == WAIT_OBJECT_0, "probe timer failed");
      return;
    }
#endif
    std::this_thread::sleep_for(microseconds(500));
  };
  struct Link {
    const char* name;
    int up_ms, down_ms, jitter_ms;
    bool drop(int i, bool reply) const {
      if (std::string_view(name) == "loss") {
        // Three missing requests and two missing replies per 100 probes.
        return reply ? (i == 29 || i == 75) : (i == 11 || i == 52 || i == 88);
      }
      return std::string_view(name) == "outage" && !reply && i >= 25 && i < 50;
    }
    milliseconds delay(int i, bool reply) const {
      // Repeatable independent delay patterns can also reorder packets.
      const int offset = (i * (reply ? 53 : 71) + (reply ? 31 : 7)) % (2 * jitter_ms + 1);
      return milliseconds((reply ? down_ms : up_ms) + offset - jitter_ms);
    }
  };
  constexpr Link cases[] = {{"control", 0, 0, 0}, {"distance", 90, 90, 0},
      {"jitter", 60, 60, 50}, {"loss", 30, 30, 10}, {"outage", 30, 30, 0},
      {"slow-upload", 180, 10, 0}};
  constexpr int count = 100;
  for (const Link& link : cases) {
    const std::string prefix = std::string(link.name) + "/";
    auto probe = [&](int id) { return prefix + std::to_string(id); };
    if (host) {
      Require(Receive(socket) == prefix + "start", "link test start");
      Send(socket, remote_address, prefix + "ok");
    } else {
      Exchange(socket, prefix + "start", prefix + "ok");
    }
    const auto start = Clock::now();
    std::multimap<Clock::time_point, int> pending;
    std::set<int> expected;
    auto sent = [&](int id) { return start + milliseconds(40 * id); };
    for (int i = 0; i < count; ++i) {
      if (link.drop(i, false)) continue;
      if (!host) pending.emplace(sent(i) + link.delay(i, false), i);
      if (host || !link.drop(i, true)) expected.insert(i);
    }
    const size_t target = expected.size();
    std::vector<double> times;
    int highest = -1, reordered = 0;
    auto last = start;
    double max_gap = 0;
    while (!expected.empty() || !pending.empty()) {
      const auto now = Clock::now();
      Require(now - start < seconds(7), "degraded link missed a surviving packet");
      while (!pending.empty() && pending.begin()->first <= now) {
        Send(socket, host ? remote_address : address, probe(pending.begin()->second));
        pending.erase(pending.begin());
      }
      if (expected.empty()) {
        if (!pending.empty()) wait_for_packet();
        continue;
      }
      Store32(At(from_length), 16);
      const uint32_t n = Invoke(0x14, {0, socket, receive_buffer, 512, 0, remote_address, from_length});
      if (n == 0xFFFFFFFF) {
        Equal(Invoke(0x1B, {}), 10035, "link test receive would-block");
        Tick();
        wait_for_packet();
        continue;
      }
      Require(n > prefix.size() && n <= 512, "link test packet length");
      const std::string payload(reinterpret_cast<char*>(At(receive_buffer)), n);
      const int id = std::stoi(payload.substr(prefix.size()));
      Require(payload == probe(id) && expected.erase(id) == 1, "unexpected link test packet");
      const auto received = Clock::now();
      if (host) {
        if (!link.drop(id, true)) pending.emplace(received + link.delay(id, true), id);
      } else {
        if (id < highest) ++reordered;
        highest = std::max(highest, id);
        if (!times.empty()) max_gap = std::max(max_gap, duration<double, std::milli>(received-last).count());
        last = received;
        times.push_back(duration<double, std::milli>(received-sent(id)).count());
      }
    }
    if (!host) {
      Require(times.size() == target && highest == count - 1, "missing end of link test");
      std::sort(times.begin(), times.end());
      std::printf("LINK %s replies=%zu/%d median_ms=%.1f p95_ms=%.1f max_gap_ms=%.1f reordered=%d\n",
          link.name, target, count, times[target/2], times[(95*target-1)/100], max_gap, reordered);
      std::fflush(stdout);
    }
  }
}

// Optional loopback latency check. One packet in flight, no HTTP or poll sleeps in the timed loop.
void BenchPeer(uint32_t socket, bool host) {
  if (!std::getenv("C2_UDP_BENCH")) return;
  using namespace std::chrono;
  constexpr int warmup = 200, samples = 4000;
  std::vector<double> times;
  times.reserve(samples);
  std::string packet(256, 'x');
  const auto deadline = steady_clock::now() + seconds(10);
  for (int i = -warmup; i < samples; ++i) {
    Store32(reinterpret_cast<uint8_t*>(packet.data()), uint32_t(i));
    const auto start = steady_clock::now();
    if (!host) Send(socket, address, packet);
    for (;;) {
      Store32(At(from_length), 16);
      const uint32_t size = Invoke(0x14, {0, socket, receive_buffer, 512, 0, remote_address, from_length});
      if (size == 0xFFFFFFFF) {
        Equal(Invoke(0x1B, {}), 10035, "benchmark receive would-block");
        Require(steady_clock::now() < deadline, "benchmark timeout");
        std::this_thread::yield();
        continue;
      }
      Require(size == packet.size() && !std::memcmp(At(receive_buffer), packet.data(), size), "packet sequence and payload");
      break;
    }
    if (host) Send(socket, remote_address, packet);
    else if (i >= 0) times.push_back(duration<double, std::micro>(steady_clock::now() - start).count());
  }
  if (!host) {
    std::sort(times.begin(), times.end());
    std::printf("UDP loopback 256 bytes, %d round trips: median %.2f us, p95 %.2f us\n",
                samples, times[samples / 2], times[95 * samples / 100]);
  }
}
void CheckHostQos(bool enabled = true, const std::string& payload = "") {
  Store32(At(attributes), session_info);
  Equal(Invoke(0x46, {0, 1, 0, attributes, 0, 0, 0, 0, 4, 0, 0, 0, token_output}), 0, "retrieve host QoS over HTTP");
  const uint32_t qos = Load32(At(token_output));
  Require(bool(At(qos)[8] & 2) == enabled, "host listener CONTACTED state");
  Require(Load16(At(qos + 14)) == payload.size(), "guest sees only title QoS payload length");
  Require(bool(At(qos)[8] & 8) == !payload.empty(), "DATA_RECEIVED excludes protocol metadata");
  if (payload.empty()) Equal(Load32(At(qos + 16)), 0, "no guest pointer for empty QoS payload");
  else Require(std::memcmp(At(Load32(At(qos + 16))), payload.data(), payload.size()) == 0, "published QoS payload preserved");
  Equal(Invoke(0x48, {0, qos}), 0, "release QoS result");
}
// Two real backend clients against the standalone LAN directory on loopback.
// No fixture HTTP extensions are available on that server.
void PrivateLan(bool host) {
  sessions::SetScreen(sessions::Screen::Menu);
  if (host) {
    SetAttributes(); Create(true);
    Equal(Member(0, true, true), 0, "LAN host admission");
    const auto sock = OpenSocket();
    Equal(Invoke(0x45, {0, session_info, 0, 0, 0, 1}), 0, "LAN listener");
    Require(Receive(sock) == "probe", "LAN probe");
    Send(sock, remote_address, "ready");
    Require(Receive(sock) == "join", "LAN join");
    Equal(Invoke(0x3C, {0, Load32(At(remote_address + 4)), attributes, attributes + 40}), 0, "guest address");
    const auto guest = Load64(At(attributes + 20));
    Require(guest && guest != account->me().xuid, "distinct guest");
    Equal(Member(guest, true), 0, "LAN admission");
    Send(sock, remote_address, "joined");
    Require(Receive(sock) == "leave", "LAN leave");
    Equal(Member(guest, false), 0, "LAN removal");
    Delete();
    Send(sock, remote_address, "left");
    Equal(Invoke(4, {0, sock}), 0, "close host");
  } else {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(7);
    while (!Search()) {
      Require(std::chrono::steady_clock::now() < until, "LAN discovery timeout");
      Tick(); std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    Copy(At(session_info), At(Load32(At(search_output + 4))), 60);
    Create(false); Equal(Member(0, true, true), 0, "LAN guest admission");
    Equal(Invoke(0x39, {0, session_info + 8, session_info, token_output}), 0, "LAN host address");
    const auto sock = OpenSocket();
    Store32(At(address + 4), Load32(At(token_output)));
    Exchange(sock, "probe", "ready");
    Exchange(sock, "join", "joined");
    Exchange(sock, "leave", "left");
    Require(Search() == 0, "ended LAN game still listed");
    Delete(); Equal(Invoke(4, {0, sock}), 0, "close guest");
  }
}

void Host() {
  using sessions::CheckSoloLobby;
  using sessions::SoloState;
  using sessions::Screen;
  sessions::MenuTransition transition;
  auto frame = [&](Screen observed, double now) {
    const auto screen = transition.Advance(observed, now, sessions::HasActiveSession());
    sessions::SetScreen(screen);
    account->SetMultiplayerActive(screen == Screen::Menu || screen == Screen::Browser || sessions::HasActiveSession());
    return screen;
  };
  Require(frame(Screen::Unobserved, 0) == Screen::Offline && live::Snapshot().local_only,
          "Boot without a movie stays offline");
  Fill(At(message_buffer), 0, 28);
  Store32(At(message_buffer), object); Store32(At(message_buffer + 4), 0x2F);
  Equal(Message(0xB0010, 28), 0x800704DD, "No fake successful LIVE lobby without a service");
  frame(Screen::Menu, 1);
  Require(frame(Screen::Offline, 2) == Screen::Offline && frame(Screen::Unobserved, 3) == Screen::Offline &&
          live::Snapshot().token.empty(), "Returning to campaign clears pending transition");
  frame(Screen::Menu, 4);
  Require(frame(Screen::Unobserved, 50) == Screen::Offline, "Unconfirmed launch cannot stay online forever");
  frame(Screen::Browser, 51);
  Require(frame(Screen::Unobserved, 52) == Screen::Menu, "Keep identity but end background browsing");
  const auto reconnect = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (!live::Online() && std::chrono::steady_clock::now() < reconnect) {
    Tick(); std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  Require(live::Online(), "Restored profile reconnects on multiplayer entry");
  frame(Screen::Menu, 55);
  for (int i = 0; i < 600; ++i)
    Require(frame(Screen::Unobserved, 55 + i / 30.0) == Screen::Menu && live::Online(),
            "Lost authentication between Create Match and XSessionCreate");
  SetAttributes(); Create(true);
  const auto stale = sessions::HostedSessionId();
  Require(!stale.empty() && Control("/fixture/state").at("sessions").contains(stale),
          "Host listing missing after frontend disappeared");
  frame(Screen::Unobserved, 120);
  Require(live::Online(), "Registered session takes over from menu before transition expires");
  Control("/fixture/fail-sessions", {{"enabled", true}});
  Delete();
  Require(!sessions::HasActiveSession() && sessions::HostedSessionId().empty(), "Offline directory left a phantom host");
  frame(Screen::Menu, 121);
  Control("/fixture/fail-sessions", {{"enabled", false}});
  http::Request(endpoint, "DELETE", "/api/sessions/" + stale, "", live::Snapshot().token);
  SetAttributes(); Create(true);
  sessions::SetScreen(Screen::SoloLobby);
  Require(CheckSoloLobby(0) == SoloState::Protected, "Ignore a lobby without a registered host");
  Equal(Member(host_xuid, true, true), 0, "add host before solo test");
  Require(CheckSoloLobby(1) == SoloState::Waiting && CheckSoloLobby(271) == SoloState::Warn, "Solo warning");
  Equal(Member(joiner_xuid, true), 0, "join just before deadline");
  Require(CheckSoloLobby(301) == SoloState::Protected && CheckSoloLobby(1000) == SoloState::Protected,
          "Second member protects lobby even if UI still says one");
  Equal(Member(joiner_xuid, false), 0, "remote member leaves");
  Require(CheckSoloLobby(1001) == SoloState::Waiting && CheckSoloLobby(1300) == SoloState::Warn, "New solo timer");
  sessions::SetScreen(Screen::SharedLobby);
  Require(CheckSoloLobby(1301) == SoloState::Protected, "Visible second player takes priority");
  sessions::SetScreen(Screen::SoloLobby);
  Store32(At(message_buffer), object); Equal(Message(0xB0014, 4), 0, "start round");
  Require(CheckSoloLobby(2000) == SoloState::Protected && CheckSoloLobby(2400) == SoloState::Protected,
          "Running match survives even if a stale lobby is visible");
  Equal(Message(0xB0015, 4), 0, "end round");
  Require(CheckSoloLobby(2401) == SoloState::Waiting && CheckSoloLobby(2671) == SoloState::Warn &&
          CheckSoloLobby(2700.99) == SoloState::Waiting && CheckSoloLobby(2701) == SoloState::Expired &&
          !sessions::HasActiveSession(), "Expire once after five uninterrupted minutes alone");
  const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (!Control("/fixture/state").at("sessions").empty()) {
    Require(std::chrono::steady_clock::now() < limit, "Solo lobby still listed after timeout");
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  sessions::SetScreen(Screen::Menu);
  Require(net::TakeTrafficSample().since_rx_ms == -1, "no receive timestamp by default");
  net::SetTrafficTracing(true);
  SetAttributes(); Create(true); Equal(Member(host_xuid, true, true), 0, "host local member");
  Equal(Invoke(0x45, {0, session_info, 0, 0, 0, 1}), 0, "native title ENABLE-only QoS listener");
  const auto qos_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  bool published = false;
  while (!published && std::chrono::steady_clock::now() < qos_deadline) {
    const auto state = Control("/fixture/state");
    for (const auto& session : state.at("sessions")) published |= session.contains("qos");
    if (!published) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  Require(published, "host QoS reached actual local HTTP server");
  const uint32_t socket = OpenSocket(); Event("host-ready");
  Require(Receive(socket) == "probe", "first uncompressed packet");
  Send(socket, remote_address, "ready");
  Require(Receive(socket) == "join", "host received join");
  Require((Load32(At(remote_address + 4)) & 0xFF000000u) == 0xAB000000u, "peer XNADDR token returned by recvfrom");
  Equal(Invoke(0x3C, {0, Load32(At(remote_address + 4)), attributes, attributes + 40}), 0, "resolve join sender");
  Require(std::memcmp(At(attributes + 40), At(session_info), 8) == 0, "unicast preserves session key ID");
  const uint8_t reserved[8]{};
  Require(!std::memcmp(At(attributes + 28), reserved, sizeof(reserved)), "clock tag leaked into guest XNADDR");
  if (lan_clock::Enabled()) {
    const auto reading = lan_clock::display.Observe(21, 25, std::chrono::steady_clock::now());
    Require(reading.host && reading.peers == 1 && reading.remote == 23, "missing real UDP clock report");
  }
  Equal(Member(joiner_xuid, true), 0, "host admits remote member");
  Event("host-admitted"); Send(socket, remote_address, "joined");
  const auto sample = net::TakeTrafficSample();
  Require(sample.tx == 2 && sample.rx == 2 && sample.tx_bytes == 11 && sample.rx_bytes == 9 &&
          sample.since_rx_ms >= 0 && sample.joins == 2 && !sample.join_fail &&
          !sample.rx_fail && !sample.tx_fail && !sample.relay_tx && !sample.relay_rx,
          "local and remote member calls and two direct packets each way");
  if (lan_clock::Enabled() && lan_clock::CompactEnabled() && !std::getenv("C2_FIXTURE_MIXED")) {
    Require(sample.compact_tx == 2 && sample.compact_rx == 1 && sample.saved_tx_bytes >= 24 &&
            sample.saved_rx_bytes >= 10, "negotiate direct LAN headers after first offer");
  } else {
    Require(!sample.compact_tx && !sample.compact_rx && !sample.saved_tx_bytes &&
            !sample.saved_rx_bytes, "ordinary header when either side opts out");
  }
  const auto empty = net::TakeTrafficSample(true);
  Require(!empty.tx && !empty.rx && !empty.joins && empty.since_rx_ms >= 0 &&
          net::TakeTrafficSample().since_rx_ms == -1, "drain counters and reset gap at session boundary");
  net::SetTrafficTracing(false);
  BenchPeer(socket, true);
  for (const auto& [command, flags] : {std::pair{"disable", 2u}, std::pair{"enable", 1u},
                                     std::pair{"data", 4u}, std::pair{"release", 16u}, std::pair{"enable", 1u}}) {
    Require(Receive(socket) == command, "host received listener state command");
    const bool data = flags == 4;
    if (data) Copy(At(attributes), "fixture-qos", 11);
    Equal(Invoke(0x45, {0, session_info, data ? attributes : 0, data ? 11u : 0u, 0, flags}), 0, "update QoS listener state");
    Send(socket, remote_address, command);
  }
  Require(Receive(socket) == "third", "host received full probe");
  Require(!net::TakeTrafficSample().rx, "disabled traffic trace remains empty");
  net::SetTrafficTracing(true);
  Equal(Member(third_xuid, true), 0x80070008, "host rejects third member when full");
  Event("host-full-rejected"); Send(socket, remote_address, "full");
  Require(Receive(socket) == "leave", "host received leave");
  const auto rejected = net::TakeTrafficSample();
  Require(rejected.joins == 1 && rejected.join_fail == 1 && rejected.rx == 1, "full lobby rejection recorded");
  // Introduce a known pause between reads, spanning two sample windows.
  std::this_thread::sleep_for(std::chrono::milliseconds(60));
  Require(net::TakeTrafficSample().since_rx_ms >= 50, "pending receive gap survives a counter drain");
  Equal(Member(joiner_xuid, false), 0, "host removes remote member");
  Event("host-left"); Send(socket, remote_address, "left");
  Require(Receive(socket) == "rejoin", "host received rejoin");
  Equal(Member(joiner_xuid, true), 0, "returning player takes a slot");
  Equal(Member(joiner_xuid, true), 0, "repeat join is idempotent");
  const auto rejoin = net::TakeTrafficSample();
  Require(rejoin.joins == 2 && !rejoin.join_fail && rejoin.leaves == 1 &&
          !rejoin.leave_fail && rejoin.max_rx_gap_ms >= 50, "leave, read gap and rejoin counted");
  net::SetTrafficTracing(false);
  Send(socket, remote_address, "rejoined");
  TestDegradedLink(socket, true);
  Require(Receive(socket) == "end", "host received end request");
  Delete(); Event("host-ended"); Send(socket, remote_address, "ended");
  Equal(Invoke(4, {0, socket}), 0, "close host UDP");
}
void Joiner() {
  for (uint32_t type : {1u, 5u, 2u}) {
    Require(Search(game_mode, search_size, 0, 0, type, 0x3F80000012345678ULL) == (type != 2),
            "only 32-bit filters ignore union padding");
    Require(Search(game_mode, search_size, 0, 0, type, 0x4000000000000000ULL) == 0,
            "different property value must miss");
  }
  Require(Search(game_mode + 1) == 0, "no-match filter returns zero results");
  Require(Search(game_mode, search_size, 0, map_value + 1) == 0, "optional title map context no-match");
  Require(Search(game_mode, search_size, 0, map_value) == 1, "optional title map context match");
  Require(Search() == 1, "find advertised game");
  uint8_t kid[8]{};
  Require(sessions::HostGamertag(host_xuid) == "FixtureHost" && sessions::FriendJoinableSession(host_xuid, kid),
          "Reuse explicit search for the host name and joinable friend");
  Require(std::memcmp(kid, At(Load32(At(search_output + 4))), 8) == 0, "Friend lookup reuses the right session");
  sessions::ClearDirectory();
  const auto lookups = [] {
    const auto state = Control("/fixture/state");
    size_t total = 0;
    for (const auto& request : state.at("requests"))
      if (request.at("method") == "GET" && request.at("path").get<std::string>().starts_with("/api/sessions?")) ++total;
    return total;
  };
  sessions::SetScreen(sessions::Screen::Menu);
  const auto quick = [](uint32_t mode) { return Search(mode, search_size, 0, 0, 0, 0, 1); };
  const auto initial = lookups();
  for (auto mode : {3u, 1u, 4u, 2u}) Require(quick(mode) == 0, "Quick Match must still filter each mode");
  Require(lookups() == initial + 1, "four Quick Match modes should share one GET");
  quick(2); quick(2);
  Require(lookups() == initial + 3, "a retry must refresh the listing");
  sessions::ClearDirectory();
  quick(1);
  Require(lookups() == initial + 4, "clearing the directory must invalidate Quick Match");
  std::this_thread::sleep_for(std::chrono::milliseconds(180));
  quick(3);
  Require(lookups() == initial + 5, "a later Quick Match must refresh the listing");
  const auto custom = [](uint32_t mode) { return Search(mode, search_size, 0, 0, 0, 0, 5); };
  for (auto mode : {1u, 4u, 2u, 3u}) Require(custom(mode) == 0, "custom mode filters still apply");
  Require(lookups() == initial + 6, "Custom Match uses one new listing, separate from Quick Match");
  custom(3); custom(3);
  Require(lookups() == initial + 8, "explicit custom refresh must be fresh");
  Require(Search() == 1 && lookups() == initial + 9, "other searches must bypass these batches");
  sessions::ClearDirectory();
  const auto before = lookups();
  for (int i = 0; i < 200; ++i) {
    sessions::FriendJoinableSession(host_xuid, kid);
    sessions::HostGamertag(host_xuid);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  Require(lookups() == before, "A hidden list fetched lobbies");
  sessions::SetScreen(sessions::Screen::Browser);
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (!sessions::FriendJoinableSession(host_xuid, kid)) {
    Require(std::chrono::steady_clock::now() < until, "Visible browser did not refresh");
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  for (int i = 0; i < 200; ++i) sessions::FriendJoinableSession(host_xuid, kid);
  Require(lookups() == before + 1, "Visible browser duplicated a listing request");
  sessions::SetScreen(sessions::Screen::Menu);
  uint32_t result = Load32(At(search_output + 4));
  Require(Load32(At(result + 0x3C)) == 1 && Load32(At(result + 0x44)) == 1, "one host and one open public slot");
  Copy(At(session_info), At(result), 60);
  const auto original_info = std::vector<uint8_t>(At(session_info), At(session_info) + 60);
  CheckHostQos();
  Search(game_mode, 8, 0x8007007A); // size failure must not look like empty success
  Create(false); Equal(Member(joiner_xuid, true, true), 0, "joiner local member");
  // Advance to an opaque token ending in FF. It must still send to just the host.
  for (uint32_t i = 1; i <= 254; ++i) {
    Store64(At(attributes), i);
    Equal(Invoke(0x39, {0, session_info + 8, attributes, token_output}), 0, "prior peer mapping");
    if ((Load32(At(token_output)) & 255) == 254) break;
  }
  Equal(Invoke(0x39, {0, session_info + 8, session_info, token_output}), 0, "map host XNADDR");
  Equal(Load32(At(token_output)) & 255, 255, "exercise FF token");
  const uint32_t peer = Load32(At(token_output)); Require((peer & 0xFF000000u) == 0xAB000000u, "secure peer token");
  Equal(Invoke(0x42, {0, peer}), 2, "peer connection mapping ready");
  const uint32_t socket = OpenSocket();
  Fill(At(address), 0, 16); Store16(At(address), 2); Store16(At(address + 2), 1001); Store32(At(address + 4), peer);
  Exchange(socket, "probe", "ready");
  if (lan_clock::Enabled()) lan_clock::display.Observe(23, 25, std::chrono::steady_clock::now());
  Exchange(socket, "join", "joined");
  if (lan_clock::Enabled()) {
    const auto reading = lan_clock::display.Observe(23, 25, std::chrono::steady_clock::now());
    Require(!reading.host && reading.peers == 1 && reading.target == 21, "missing real UDP timer correction");
  }
  BenchPeer(socket, false);
  CheckHostQos();
  Exchange(socket, "disable", "disable"); CheckHostQos(false);
  Exchange(socket, "enable", "enable"); CheckHostQos();
  Exchange(socket, "data", "data"); CheckHostQos(true, "fixture-qos");
  // The service transports only opaque data; malformed metadata must never
  // become guest payload or imply an enabled listener. Legacy data stays valid.
  const auto service_state = Control("/fixture/state");
  const auto session_id = service_state.at("sessions").begin().key();
  const auto saved_wire = service_state.at("sessions").begin().value().at("qos");
  for (const auto* malformed : {"52584C51", "52584C510201000000000000", "52584C510102000000000000",
                                "52584C510101000000000001", "52584C510101000000000401"}) {
    Control("/fixture/qos-wire", {{"id", session_id}, {"data", malformed}}); CheckHostQos(false);
  }
  Control("/fixture/qos-wire", {{"id", session_id}, {"data", "666978747572652D716F73"}});
  CheckHostQos(true, "fixture-qos");
  Control("/fixture/qos-wire", {{"id", session_id}, {"data", saved_wire}});
  Exchange(socket, "release", "release"); CheckHostQos(false);
  Exchange(socket, "enable", "enable"); CheckHostQos();
  Require(Search() == 1, "full game is still discoverable with explicit zero capacity");
  result = Load32(At(search_output + 4));
  Require(Load32(At(result + 0x3C)) == 0 && Load32(At(result + 0x44)) == 2, "server advertises full capacity");
  Exchange(socket, "third", "full");
  Control("/fixture/fail-sessions", {{"enabled", true}});
  Search(game_mode, search_size, 0x8007065B);
  Control("/fixture/fail-sessions", {{"enabled", false}});
  Require(Search() == 1, "discovery recovers after service failure");
  Equal(Member(joiner_xuid, false, true), 0, "joiner local leave");
  Exchange(socket, "leave", "left");
  Require(Search() == 1 && Load32(At(Load32(At(search_output + 4)) + 0x3C)) == 1, "leaving reopens public slot");
  Delete();
  Create(false);
  Equal(Member(joiner_xuid, true, true), 0, "rejoin existing game");
  Exchange(socket, "rejoin", "rejoined");
  TestDegradedLink(socket, false);
  Require(Search() == 1 && Load32(At(Load32(At(search_output + 4)) + 0x44)) == 2,
          "rejoin and duplicate admission occupy exactly one additional slot");
  Exchange(socket, "end", "ended");
  Require(Search() == 0, "ended host disappears from discovery");
  Delete(); Equal(Invoke(4, {0, socket}), 0, "close joiner UDP");
  Require(std::memcmp(At(session_info), original_info.data(), original_info.size()) == 0, "session identity preserved through calls");
  Event("joiner-pass");
}
}

static void CheckLanHeaders() {
  namespace wire = rexglue_guide::lan_packet;
  for (unsigned i = 0; i < 2048; ++i) {
    std::array<uint8_t,wire::Full> full{}, restored{};
    for (unsigned j = 0; j < full.size(); ++j) full[j] = uint8_t(31*i + 71*j + i*j);
    std::memcpy(full.data(),"RXS3",4);
    std::memcpy(full.data()+24,wire::Prefix,6);
    std::memcpy(full.data()+36,(i & 1) ? "C2D1" : "C2H1",4);
    if (i & 2) std::memcpy(full.data()+12,full.data()+8,4);
    if (i & 4) std::memcpy(full.data()+40,wire::Offer,4);
    auto p = full;
    const auto bytes = wire::Pack(p.data());
    Require(bytes >= 36 && bytes <= 44, "compact wire length");
    for (size_t n=0; n<bytes; ++n)
      Require(!wire::Expand(p.data(),n,restored.data()), "incomplete prefix rejected");
    std::fill(p.begin()+bytes,p.end(),0x7f);
    Require(wire::Expand(p.data(),p.size(),restored.data()) == bytes && full == restored,
            "restore all address, port, sequence, session and timer bytes");
    for (size_t offset : {0u,24u,29u,36u}) {
      auto unsupported = full;
      unsupported[offset] ^= 1;
      auto untouched = unsupported;
      Require(wire::Pack(unsupported.data()) == wire::Full && unsupported == untouched,
              "unknown headers preserved byte for byte");
    }
  }
}

static void CheckLanClock() {
  namespace lc = rexglue_guide::lan_clock;
  using namespace std::chrono_literals;
  Require(lc::Parse("2:05") == 125 && lc::Parse("0:00") == 0 && lc::Parse("123:59") == 7439,
          "parse HUD timer");
  for (const char* bad : {"-1:00", "0:60", "0:0", "0:0x", "", "30", "2:01 "})
    Require(lc::Parse(bad) == lc::None, "non-clock HUD ignored");
  const lc::Kid id{0x81,1,2,3,4,5,6,7}, other{0x82};
  const lc::Stamp t = lc::Stamp{} + 2s;
  uint8_t field[8]{};
  lc::DisplayClock host, client;
  host.Reset(id, host_xuid, host_xuid);
  client.Reset(id, joiner_xuid, host_xuid);
  Require(!host.Write(field,id,host_xuid,joiner_xuid,t), "legacy peers see original header");
  Require(!client.Write(field,id,joiner_xuid,third_xuid,t), "client only reports to host");
  Require(client.Observe(12,15,t).target == 12, "old host uses native timer");
  Require(client.Write(field,id,joiner_xuid,host_xuid,t) && lc::DisplayClock::Tagged(field) &&
          host.Receive(field,id,joiner_xuid,1,t), "negotiate clock within existing wrapper");
  Require(host.Observe(10,15,t).target == 10 && host.Write(field,id,host_xuid,joiner_xuid,t),
          "host is authoritative");
  Require(!client.Receive(field,other,host_xuid,1,t) && !client.Receive(field,id,third_xuid,1,t),
          "reject wrong session or sender");
  Require(client.Receive(field,id,host_xuid,0xffffffffu,t) && client.Receive(field,id,host_xuid,0,t) &&
          !client.Receive(field,id,host_xuid,0,t) && !client.Receive(field,id,host_xuid,0xfffffffeu,t),
          "clock sequence wrap and replay");
  Require(client.Observe(12,25,t).target == 12 && client.Observe(600,15,t).target == 600,
          "reject cross-phase or excessive changes");
  Require(client.Observe(12,15,t).target == 10, "correct two seconds of display offset");
  client.Painted(12,10,t);
  Require(client.Write(field,id,joiner_xuid,host_xuid,t) && host.Receive(field,id,joiner_xuid,2,t) &&
          host.Observe(10,15,t).reported == 10, "report actual painted result");
  Require(client.Observe(9,15,t + 651ms).target == 9, "stale samples ignored");
  Require(host.Receive(field,id,third_xuid,5,t) && !host.Receive(field,id,joiner_xuid,1,t),
          "reject older packet while the same client is connected");
  host.ForgetPeer(joiner_xuid);
  Require(host.Observe(10,15,t).peers == 1 && !host.Write(field,id,host_xuid,joiner_xuid,t) &&
          host.Receive(field,id,joiner_xuid,1,t) && host.Observe(10,15,t).peers == 2,
          "rejoining the same host after a restart leaves other clocks intact");
  client.Reset(other,joiner_xuid,host_xuid);
  Require(!client.Receive(field,id,host_xuid,3,t) && client.Observe(8,15,t).peers == 0,
          "clear state when rejoining");
  client.Reset();
  Require(!client.Write(field,id,joiner_xuid,host_xuid,t), "offline header unchanged");
}

int main(int argc, char** argv) {
  try {
    CheckLanHeaders();
    if (argc == 4 && std::getenv("C2_FIXTURE_MIXED") && std::string(argv[1]) == std::getenv("C2_FIXTURE_MIXED")) {
#ifdef _WIN32
      _putenv_s("C2_LAN_COMPACT","0");
#else
      setenv("C2_LAN_COMPACT","0",1);
#endif
    }
    CheckLanClock();
    Require(argc == 4, "usage: client host|joiner http://127.0.0.1:port directory");
    const bool host = std::string(argv[1]) == "host";
    Require(host || std::string(argv[1]) == "joiner", "invalid fixture role");
    Require(http::ParseUrl(argv[2], &endpoint) && endpoint.host == "127.0.0.1" && !endpoint.tls && endpoint.port,
            "fixture must connect exclusively to loopback");
#ifdef _WIN32
    _putenv_s("REXLIVELESS_SERVER", argv[2]);
#else
    setenv("REXLIVELESS_SERVER", argv[2], 1);
#endif
    const bool standalone = std::getenv("C2_TEST_DIRECTORY") != nullptr;
    std::filesystem::create_directories(argv[3]); image.title_id = standalone ? 0x534507EF : 0x534507D3;
#define REX_ROUTE(name, ordinal) kernel::RegisterExport(kernel::Library::Xam, ordinal, Original);
#include "guest_exports.inc"
#undef REX_ROUTE
    current = std::make_shared<kernel::Thread>(); current->kthread = 0x4000;
    Fill(At(0x4100), 0, 28);
    Store32(At(0x410C), kernel::NewHandle(std::make_shared<kernel::Object>(kernel::ObjType::Event)));
    InstallExports();
    auto backend = CreateServerBackend(argv[3]); account = backend.get();
    if (standalone) Require(backend->SetLanAddress("127.0.0.1:" + std::to_string(endpoint.port)).empty(), "LAN picker");
    bool done = false, signed_in = false;
    backend->SignIn(host ? "FixtureHost" : "FixtureJoiner", "fixture-only", [&](const Result& r) { done = true; signed_in = r.ok; });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while ((!done || !backend->connected()) && std::chrono::steady_clock::now() < deadline) {
      Tick(); std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    Require(done && signed_in && backend->connected(), "real HTTP backend login and sync");
    live::Attach(0, backend.get()); Require(live::Online(), "authenticated connected online gate");
    if (standalone) PrivateLan(host);
    else if (host) Host(); else Joiner();
    backend->SignOut(); Require(!live::Online(), "signout closes online gate");
    live::Attach(0, nullptr); Shutdown(); account = nullptr;
    std::puts("PASS: production guest imports against loopback HTTP and UDP");
    return 0;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "FAIL: %s\n", error.what());
    live::Attach(0, nullptr); Shutdown();
    return 1;
  }
}
