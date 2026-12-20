// Exercise the production backend with explicitly ordered HTTP completions.
// No sockets, HTTP library, credentials, or production service are used.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>
#include "../third_party/rexliveless/src/server_backend.cpp"

namespace logx { void Write(Level, const char*, ...) {} }

namespace fixture {
using namespace rexglue_guide;
struct Pending {
    http::Worker* owner;
    std::string path, token;
    http::Worker::Done callback;
    std::string body;
};
struct Ready {
    http::Worker* owner;
    http::Worker::Done callback;
    http::Response response;
};
std::deque<Pending> pending;
std::deque<Ready> ready;

void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void Respond(const std::string& path, const std::string& token, int status, std::string body) {
    const auto it = std::find_if(pending.begin(), pending.end(), [&](const Pending& request) {
        return request.path == path && request.token == token;
    });
    Require(it != pending.end(), "Expected HTTP request was not queued");
    ready.push_back({it->owner, std::move(it->callback), {status, std::move(body), {}}});
    pending.erase(it);
}
void Forget(http::Worker* owner) {
    std::erase_if(pending, [=](const Pending& request) { return request.owner == owner; });
    std::erase_if(ready, [=](const Ready& response) { return response.owner == owner; });
}
} // namespace fixture

namespace rexglue_guide::http {
Worker::Worker() = default;
Worker::~Worker() { fixture::Forget(this); }
void Worker::Post(Endpoint, std::string, std::string path, std::string body, std::string token,
                  Done done, std::string) {
    if (!enabled_) return;
    fixture::pending.push_back({this, std::move(path), std::move(token), std::move(done), std::move(body)});
}
void Worker::Pump() {
    std::deque<fixture::Ready> completions;
    for (auto it = fixture::ready.begin(); it != fixture::ready.end();) {
        if (it->owner != this) { ++it; continue; }
        completions.push_back(std::move(*it));
        it = fixture::ready.erase(it);
    }
    for (auto& response : completions)
        if (response.callback) response.callback(response.response);
}
size_t Worker::pending() const {
    return std::count_if(fixture::pending.begin(), fixture::pending.end(),
                         [this](const fixture::Pending& request) { return request.owner == this; });
}
bool ParseUrl(const std::string& url, Endpoint* endpoint) {
    fixture::Require(url == "http://fixture.invalid:36100", "Unexpected fixture endpoint");
    *endpoint = {"fixture.invalid", 36100, false};
    return true;
}
} // namespace rexglue_guide::http

namespace fixture {
using nlohmann::json;
constexpr const char* kEndpoint = "http://fixture.invalid:36100";
constexpr uint64_t kA = 0x0009000000001234ULL, kB = 0x0009000000005678ULL;
json ProfileJson(bool second = false) {
    return {{"gamertag", second ? "Fixture Two" : "Fixture One"},
            {"xuid", second ? "0009000000005678" : "0009000000001234"},
            {"gamerpic", second ? 2 : 1}};
}
json SyncJson(bool second = false) {
    return {{"me", ProfileJson(second)}, {"friends", json::array()},
            {"requests", json::array()}, {"notifications", json::array()},
            {"messages", json::array()}, {"public_ip", "127.0.0.1"}};
}
std::unique_ptr<Backend> NewBackend(const std::filesystem::path& root, const std::string& name) {
    const auto directory = root / name;
    std::filesystem::create_directories(directory);
    return CreateServerBackend(directory);
}
void Login(Backend& backend, bool second = false) {
    bool success = false;
    backend.SignIn(second ? "Fixture Two" : "Fixture One", "fixture-only-password",
                   [&](const Result& result) { success = result.ok; });
    Respond("/api/account/login", "", 200,
            json{{"token", second ? "token-b" : "token-a"}, {"profile", ProfileJson(second)}}.dump());
    backend.Update(0.0);
    Require(success && backend.signed_in(), "Fixture login did not succeed");
}
void Sync(Backend& backend, bool second = false) {
    Respond("/api/sync", second ? "token-b" : "token-a", 200, SyncJson(second).dump());
    backend.Update(0.0);
    Require(backend.connected(), "Fixture sync did not connect");
}
bool SyncPending() {
    return std::any_of(pending.begin(), pending.end(), [](const Pending& p) { return p.path == "/api/sync"; });
}
// Count requests on a simulated clock. Responses complete in the same tick.
int RunHour(Backend& backend, int status, const std::string& body) {
    int count = 0;
    for (int second = 0; second < 3600; ++second) {
        backend.Update(second);
        if (!SyncPending()) continue;
        ++count;
        Respond("/api/sync", "token-a", status, body);
        backend.Update(second);
    }
    return count;
}
void LoggedOut(const Backend& backend) {
    const auto snapshot = backend.Snapshot();
    Require(!snapshot.signed_in && !snapshot.connected && snapshot.me.xuid == 0 && snapshot.token.empty(),
            "Late response resurrected signed-out account state");
}
} // namespace fixture

int main(int argc, char** argv) {
    using namespace fixture;
    Require(argc == 2, "Pass an isolated fixture output directory");
    const auto root = std::filesystem::absolute(argv[1]) /
        ("ordered-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
#ifdef _WIN32
    _putenv_s("REXLIVELESS_SERVER", kEndpoint);
    _putenv_s("C2_LAN_CLOCK", "1");
#else
    setenv("REXLIVELESS_SERVER", kEndpoint, 1);
    setenv("C2_LAN_CLOCK", "1", 1);
#endif
    int passed = 0, failed = 0;
    const auto test = [&](const char* name, auto work) {
        try { work(); ++passed; std::printf("PASS %s\n", name); }
        catch (const std::exception& error) { ++failed; std::printf("FAIL %s: %s\n", name, error.what()); }
        Require(pending.empty() && ready.empty(), "Fixture retained callbacks after backend destruction");
    };
    test("conditional LAN heartbeat, failed request and full refresh", [&] {
        auto backend = NewBackend(root, "conditional");
        backend->SetMultiplayerActive(true);
        Login(*backend);
        auto data = SyncJson();
        data["sync_interval_seconds"] = 15;
        data["sync_tag"] = "1234567890abcdef";
        const auto sync_body = [] {
            for (const auto& p : pending)
                if (p.path == "/api/sync") return json::parse(p.body);
            throw std::runtime_error("Expected a heartbeat");
        };
        Require(!sync_body().contains("if_sync"), "first heartbeat skipped the profile");
        Respond("/api/sync", "token-a", 200, data.dump()); backend->Update(1);
        backend->Update(16);
        Require(sync_body().at("if_sync") == data["sync_tag"], "unchanged profile tag missing");
        Respond("/api/sync", "token-a", 204, ""); backend->Update(16);
        backend->Update(30);
        Require(!SyncPending() && backend->connected() && backend->me().xuid == kA, "lost state or early retry");
        backend->Update(31);
        Respond("/api/sync", "token-a", 500, ""); backend->Update(31);
        backend->Update(33);
        Require(!sync_body().contains("if_sync"), "failure recovery must use full sync");
        Respond("/api/sync", "token-a", 200, data.dump()); backend->Update(33);
        backend->SetMultiplayerActive(false);
        backend->SetMultiplayerActive(true); backend->Update(34);
        Require(!sync_body().contains("if_sync"), "new MP visit reused stale snapshot");
    });
    test("saved profile offline for an hour, leave during sync, reconnect on demand", [&] {
        const auto directory = root / "offline"; std::filesystem::create_directories(directory);
        auto account = ProfileJson(); account["server"] = kEndpoint; account["token"] = "token-a";
        std::ofstream(directory / "account.json") << account;
        auto backend = CreateServerBackend(directory);
        backend->SetMultiplayerActive(false);
        Require(RunHour(*backend, 200, SyncJson().dump()) == 0 && pending.empty(), "Offline startup made requests");
        const auto local = backend->Snapshot();
        Require(local.local_only && local.signed_in && !local.connected && local.me.xuid == kA &&
                local.token.empty() && !backend->NetworkIdentity().xuid, "Local profile exposed credentials or lost identity");
        backend->SetMultiplayerActive(true);
        backend->Update(3600);
        auto data = SyncJson(); data["sync_interval_seconds"] = 15;
        Respond("/api/sync", "token-a", 200, data.dump()); backend->Update(3600);
        Require(backend->connected(), "Could not reconnect saved profile");
        backend->Update(3614); Require(!SyncPending(), "Retried before slow heartbeat");
        backend->Update(3615); Require(SyncPending(), "Missing heartbeat");
        backend->SetMultiplayerActive(false);
        Respond("/api/sync", "token-a", 401, "{}");
        const auto pending_before = pending.size();
        for (int t = 3616; t <= 7216; ++t) {
            backend->Update(t);
            Require(!backend->CheckIdle(t, false, false, true), "Single player expired");
        }
        Require(pending.size() == pending_before && backend->signed_in() && !backend->connected() &&
                backend->me().xuid == kA && backend->Snapshot().token.empty(), "Leaked sync or lost identity outside MP");
        backend->SetMultiplayerActive(true); backend->Update(7217);
        Respond("/api/sync", "token-a", 200, data.dump()); backend->Update(7217);
        Require(backend->connected() && backend->me().xuid == kA, "Stale response invalidated new visit");
        backend->SetMultiplayerActive(false);
        const auto before_logout = pending.size();
        backend->SignOut();
        Require(backend->remembered_gamertag().empty() && pending.size() == before_logout, "Offline signout made a request");
    });
    test("five minute scoped timeout protects sessions and remembers profile", [&] {
        auto backend = NewBackend(root, "scoped-idle");
        backend->SetMultiplayerActive(true); Login(*backend); Sync(*backend);
        int notes = 0; backend->on_notification = [&](const Notification&) { ++notes; };
        Require(!backend->CheckIdle(0, false, false), "Expired on entry");
        Require(!backend->CheckIdle(269, false, false) && !notes, "Warned early");
        Require(!backend->CheckIdle(270, false, false) && notes == 1, "Missing warning");
        Require(!backend->CheckIdle(299, true, false), "Active menu expired");
        Require(!backend->CheckIdle(598, false, true), "Shared lobby expired");
        Require(!backend->CheckIdle(1800, false, true), "Protected round expired");
        Require(!backend->CheckIdle(1801, false, false, true), "Timer did not start fresh");
        Require(backend->CheckIdle(2101, false, false, true) && !backend->signed_in(), "Minimized timeout missed");
        Require(notes == 1, "Title timeout dialog must not also queue a toast");
        backend->Update(2102);
        Require(!SyncPending() && !backend->Snapshot().signed_in && backend->Snapshot().token.empty(), "Idle login loop");
        Require(!backend->CheckIdle(2600, false, false, true), "Repeated idle expiration");
        backend->SetMultiplayerActive(false); backend->Update(2700);
        Require(!SyncPending() && backend->signed_in() && backend->Snapshot().local_only, "Offline identity not restored");
        backend->SetMultiplayerActive(true); backend->Update(2701);
        Require(SyncPending(), "Re-entry failed to sync the saved player");
    });
    test("solo lobby uses the title dialog once and keeps the saved login", [&] {
        auto backend = NewBackend(root, "solo-dialog");
        backend->SetMultiplayerActive(true); Login(*backend); Sync(*backend);
        int notes = 0;
        backend->on_notification = [&](const Notification&) { ++notes; };
        backend->ExpireSoloLobby();
        backend->Update(301);
        Require(!notes && !backend->signed_in() && !SyncPending(), "Solo timeout queued another notice or sync");
        backend->SetMultiplayerActive(false);
        Require(backend->signed_in() && backend->Snapshot().local_only && backend->Snapshot().token.empty(), "Lost local profile");
        Require(!backend->remembered_gamertag().empty(), "Solo timeout forgot the saved player");
    });
    test("unreachable service cannot retry forever in idle menus", [&] {
        auto backend = NewBackend(root, "unreachable");
        backend->SetMultiplayerActive(true); Login(*backend);
        Respond("/api/sync", "token-a", 503, "{}"); backend->Update(0);
        Require(!backend->CheckIdle(1, false, false), "Timeout started too soon");
        Require(backend->CheckIdle(301, false, false), "Disconnected retries survived timeout");
        backend->Update(500);
        Require(!SyncPending() && !backend->remembered_gamertag().empty(), "Timed-out account retried or forgot profile");
    });
    test("cached pictures and failed artwork cooldown", [&] {
        auto backend = NewBackend(root, "artwork");
        backend->SetMultiplayerActive(true); Login(*backend); Sync(*backend);
        backend->ServerGamerpic(1001);
        Respond("/api/gamerpics/1001", "token-a", 503, ""); backend->Update(0);
        for (int i = 0; i < 500; ++i) backend->ServerGamerpic(1001);
        Require(std::none_of(pending.begin(), pending.end(), [](const Pending& p) {
            return p.path == "/api/gamerpics/1001";
        }), "Retried every draw");
        backend->Update(60); backend->ServerGamerpic(1001);
        Respond("/api/gamerpics/1001", "token-a", 200, "picture"); backend->Update(60);
        backend.reset();
        backend = NewBackend(root, "artwork"); backend->SetMultiplayerActive(false);
        Require(backend->ServerGamerpic(1001) == "picture" && pending.empty(), "Artwork did not survive restarts offline");
    });
    test("one hour of routine presence", [&] {
        auto backend = NewBackend(root, "hour"); Login(*backend);
        const int requests = RunHour(*backend, 200, SyncJson().dump());
        std::printf("Normal sync requests per hour: %d\n", requests);
        Require(requests == 1200, "Normal server refresh interval changed");
    });
    test("service limit and recovery", [&] {
        auto backend = NewBackend(root, "outage"); Login(*backend); Sync(*backend);
        for (int i = 3; i <= 5; ++i) {
            backend->Update(i);
            Respond("/api/sync", "token-a", 503, "Service unavailable");
            backend->Update(i);
            Require(backend->connected() == (i < 5), "Unexpected connectivity after consecutive failures");
        }
        Require(backend->signed_in() && backend->Snapshot().me.xuid == kA, "Transient failure lost identity");
        backend->Update(65);
        Respond("/api/sync", "token-a", 200, SyncJson().dump()); backend->Update(65);
        Require(backend->connected(), "Successful recovery failed");
    });
    test("one hour of failed syncs", [&] {
        auto backend = NewBackend(root, "failed-hour"); Login(*backend);
        const int requests = RunHour(*backend, 503, "Service unavailable");
        std::printf("Failed sync requests per hour: %d\n", requests);
        Require(requests <= 70 && requests >= 60, "Outage did not back off or stopped retrying");
        Require(!backend->connected() && backend->signed_in(), "Unexpected state during an outage");
    });
    const auto policy = [] {
        auto data = SyncJson();
        data["sync_interval_seconds"] = 15;
        data["menu_idle_seconds"] = 120;
        return data.dump();
    };
    test("quiet service requests and expedited actions", [&] {
        auto backend = NewBackend(root, "quiet"); Login(*backend);
        const int requests = RunHour(*backend, 200, policy());
        std::printf("Opt-in sync requests per hour: %d\n", requests);
        Require(requests == 240, "Server-selected sync interval ignored");
        backend->SendFriendRequest("Example", [](const Result& r){ Require(r.ok, "Friend action failed"); });
        Respond("/api/friends/request", "token-a", 200, "{}");
        backend->Update(3599.1); backend->Update(3599.4);
        Require(SyncPending(), "Expedited request waited for next scheduled sync");
    });
    test("idle warning, expiry, late reply and saved profile", [&] {
        auto backend = NewBackend(root, "idle"); Login(*backend);
        int notifications = 0;
        backend->on_notification = [&](const Notification&) { ++notifications; };
        int count = 0;
        for (int t = 0; t <= 105; ++t) {
            if (t) Require(!backend->CheckIdle(t, false, false), "Premature expiry");
            backend->Update(t);
            if (SyncPending()) {
                ++count;
                Respond("/api/sync", "token-a", 200, policy());
                if (t != 105) backend->Update(t);  // last reply arrives after timeout
            }
            if (t == 0) backend->CheckIdle(0, false, false);
            Require(notifications == (t < 90 ? 0 : 1), "Warning notification mismatch");
        }
        Require(!backend->CheckIdle(119.99, false, false), "Expired early with pending reply");
        Require(backend->CheckIdle(120, false, false), "Idle client did not time out");
        backend->Update(120); backend->Update(3600);
        LoggedOut(*backend);
        Require(count == 8 && notifications == 2 && !SyncPending(), "Unexpected idle syncs or toasts");
        Require(backend->remembered_gamertag() == "Fixture One", "Idle timeout forgot the account");
        Require(std::none_of(pending.begin(), pending.end(), [](const Pending& p) {
            return p.path == "/api/account/logout";
        }), "Idle timeout revoked the login");
        bool restored = false;
        backend->SignInRemembered([&](const Result& r) { restored = r.ok; });
        Respond("/api/sync", "token-a", 200, policy()); backend->Update(3601);
        Require(restored && backend->connected() && backend->Snapshot().me.xuid == kA, "Resume failed");
        backend->SignOut(); LoggedOut(*backend);
        Require(backend->remembered_gamertag().empty(), "Explicit logout failed");
    });
    test("paused menu expires without a render or a sync", [&] {
        auto backend = NewBackend(root, "minimized"); Login(*backend);
        Respond("/api/sync", "token-a", 200, policy()); backend->Update(0);
        std::vector<std::string> notes;
        backend->on_notification = [&](const Notification& n) { notes.push_back(n.text); };
        backend->CheckIdle(0, true, false);
        // No Update(), drawing or input during the entire focus wait.
        for (int tick = 1; tick < 6000; ++tick)
            Require(!backend->CheckIdle(tick / 50.0, false, false, true), "Early expiry in pause loop");
        Require(backend->connected() && notes.empty(), "Stale warning queued while minimized");
        Require(backend->CheckIdle(120, false, false, true), "Background deadline missed");
        LoggedOut(*backend);
        Require(!backend->CheckIdle(163, true, false), "Unexpected second timeout on restore");
        backend->Update(163);
        Require(!SyncPending() && notes.size() == 1 && notes.front() != kIdleWarning,
                "Restore sent traffic or replayed the warning");
        Require(backend->remembered_gamertag() == "Fixture One", "Minimized timeout revoked account");
    });
    test("restore input cannot cancel a missed deadline", [&] {
        auto backend = NewBackend(root, "suspended"); Login(*backend);
        Respond("/api/sync", "token-a", 200, policy()); backend->Update(0);
        backend->CheckIdle(0, true, false);
        Require(backend->CheckIdle(163, true, false), "A 163-second gap kept the connection alive");
        backend->Update(163);
        LoggedOut(*backend);
        Require(!SyncPending(), "Sync resumed after overdue timeout");
    });
    test("short minimize and protected background session", [&] {
        auto backend = NewBackend(root, "short-pause"); Login(*backend);
        Respond("/api/sync", "token-a", 200, policy()); backend->Update(0);
        backend->CheckIdle(0, true, false);
        Require(!backend->CheckIdle(92, false, false, true), "Short minimize timed out");
        Require(!backend->CheckIdle(97, true, false), "Resume input ignored before deadline");
        Require(!backend->CheckIdle(130, false, false, true), "Resume did not reset timer");
        Require(!backend->CheckIdle(300, false, true, true) && backend->connected(),
                "Protected lobby expired during focus change");
    });
    test("idle resets on input and cannot expire in sessions", [&] {
        auto backend = NewBackend(root, "protected"); Login(*backend);
        Respond("/api/sync", "token-a", 200, policy()); backend->Update(0);
        int notes = 0;
        backend->on_notification = [&](const Notification&) { ++notes; };
        backend->CheckIdle(0, false, false);
        backend->CheckIdle(90, false, false);
        Require(!backend->CheckIdle(120, true, false), "Input on expiry frame ignored");
        Require(!backend->CheckIdle(209, false, false) && notes == 1, "Activity did not reset timer");
        for (int t = 210; t < 3810; ++t) {
            Require(!backend->CheckIdle(t, false, true), "Lobby or match was disconnected");
            backend->Update(t);
            if (SyncPending()) {
                Respond("/api/sync", "token-a", 200, policy()); backend->Update(t);
            }
        }
        Require(backend->connected() && notes == 1, "Protected session received idle warning");
        Require(!backend->CheckIdle(3810, false, false) && !backend->CheckIdle(3929, false, false)
                && backend->CheckIdle(3930, false, false), "Leaving a lobby must start a fresh timeout");
    });
    test("ordinary LAN and invalid policy stay connected", [&] {
        auto backend = NewBackend(root, "legacy"); Login(*backend); Sync(*backend);
        backend->CheckIdle(0, false, false);
        Require(!backend->CheckIdle(3600, false, false), "Default LAN timed out");
        backend->Update(3);
        auto data = SyncJson(); data["menu_idle_seconds"] = 1; data["sync_interval_seconds"] = "bad";
        Respond("/api/sync", "token-a", 200, data.dump()); backend->Update(3);
        backend->CheckIdle(3601, false, false);
        Require(!backend->CheckIdle(7200, false, false), "Invalid timeout accepted");
        backend->Update(6);
        Respond("/api/sync", "token-a", 401, "{}"); backend->Update(6);
        LoggedOut(*backend);
        Require(backend->remembered_gamertag().empty(), "Unauthorized account kept token");
    });
    test("sync after logout", [&] {
        auto backend = NewBackend(root, "sync-logout"); Login(*backend); backend->SignOut();
        Respond("/api/sync", "token-a", 200, SyncJson().dump()); backend->Update(0.0);
        LoggedOut(*backend);
    });
    for (const int status : {200, 401}) test(status == 200 ? "old sync success after new login" : "old sync 401 after new login", [&] {
        auto backend = NewBackend(root, "account-switch-" + std::to_string(status));
        Login(*backend); backend->SignOut(); Login(*backend, true); Sync(*backend, true);
        Respond("/api/sync", "token-a", status, SyncJson().dump()); backend->Update(0.0);
        const auto state = backend->Snapshot();
        Require(state.signed_in && state.connected && state.me.xuid == kB && state.token == "token-b",
                "Old account response changed new account state");
    });
    test("pending login after logout", [&] {
        auto backend = NewBackend(root, "login-logout"); bool success = false;
        backend->SignIn("Fixture One", "fixture-only-password", [&](const Result& result) { success = result.ok; });
        backend->SignOut();
        Respond("/api/account/login", "", 200, json{{"token", "token-a"}, {"profile", ProfileJson()}}.dump());
        backend->Update(0.0); LoggedOut(*backend);
        Require(!success, "Cancelled login reported success");
        const auto account = json::parse(std::ifstream(root / "login-logout" / "account.json"));
        Require(account.value("token", "").empty(), "Cancelled login persisted credentials");
    });
    test("replacement login suspends old account sync", [&] {
        auto backend = NewBackend(root, "sync-during-login"); Login(*backend); Sync(*backend);
        bool success = false;
        backend->SignIn("Fixture Two", "fixture-only-password", [&](const Result& result) { success = result.ok; });
        backend->Update(4.0);
        Require(std::none_of(pending.begin(), pending.end(), [](const Pending& request) {
            return request.path == "/api/sync" && request.token == "token-a";
        }), "Old account started a new sync while replacement login was pending");
        Respond("/api/account/login", "token-a", 200,
                json{{"token", "token-b"}, {"profile", ProfileJson(true)}}.dump());
        backend->Update(4.0);
        Require(success, "Replacement login did not succeed");
        const auto state = backend->Snapshot();
        Require(state.signed_in && state.me.xuid == kB && state.token == "token-b",
                "Replacement login did not activate the new account");
    });
    test("remembered login after logout", [&] {
        const auto directory = root / "remembered-logout"; std::filesystem::create_directories(directory);
        auto account = ProfileJson(); account["server"] = kEndpoint; account["token"] = "token-a";
        std::ofstream(directory / "account.json") << account;
        auto backend = CreateServerBackend(directory); bool success = false;
        backend->SignInRemembered([&](const Result& result) { success = result.ok; }); backend->SignOut();
        Respond("/api/sync", "token-a", 200, SyncJson().dump()); backend->Update(0.0);
        LoggedOut(*backend); Require(!success, "Cancelled remembered login reported success");
    });
    for (int kind = 0; kind != 3; ++kind) test("malformed sync is atomic", [&] {
        auto backend = NewBackend(root, "malformed-sync-" + std::to_string(kind)); Login(*backend); Sync(*backend);
        backend->Update(4.0);
        auto malformed = SyncJson();
        malformed["me"]["gamertag"] = "Changed Name";
        malformed["me"]["gamerpic"] = 2;
        if (kind == 0) malformed["me"] = nullptr;
        if (kind == 1) malformed["friends"] = 42;
        if (kind == 2) malformed["messages"] = json::array({json{{"id", "wrong type"}}});
        Respond("/api/sync", "token-a", 200, malformed.dump()); backend->Update(4.0);
        const auto state = backend->Snapshot();
        Require(state.signed_in && state.me.xuid == kA && state.token == "token-a" && backend->me().xuid == kA &&
                state.me.gamertag == "Fixture One" && backend->me().gamertag == "Fixture One" && backend->me().gamerpic == 1,
                "Malformed sync partially replaced profile");
        const auto account = json::parse(std::ifstream(root / ("malformed-sync-" + std::to_string(kind)) / "account.json"));
        Require(account.at("xuid") == "0009000000001234" && account.at("gamertag") == "Fixture One" &&
                account.at("gamerpic") == 1, "Malformed sync persisted partial profile");
    });
    for (int kind = 0; kind != 4; ++kind) test("invalid login rejected", [&] {
        auto backend = NewBackend(root, "invalid-login-" + std::to_string(kind));
        bool finished = false, success = false;
        backend->SignIn("Fixture One", "fixture-only-password", [&](const Result& result) { finished = true; success = result.ok; });
        auto profile = ProfileJson(); std::string token = "token-a";
        if (kind == 0) profile.erase("xuid");
        if (kind == 1) profile["gamertag"] = "invalid/slash";
        if (kind == 2) token.clear();
        if (kind == 3) profile["xuid"] = "0009000000001234trailing";
        Respond("/api/account/login", "", 200, json{{"token", token}, {"profile", profile}}.dump()); backend->Update(0.0);
        Require(finished && !success, "Invalid server identity accepted as successful login");
        LoggedOut(*backend);
    });
    test("Private hub destination policy", [&] {
        using namespace rexglue_guide::lan_mode;
        Require(Allowed(0x0a4d2a02, true) && Allowed(0x0a4d2afe, true), "Peer refused");
        for (uint32_t ip : {0x0a4d2a01u, 0x0a4d2affu, 0x08080808u, 0xc0a80104u, 0x7f000001u})
            Require(!Allowed(ip, true), "Unexpected route");
        std::string host; uint16_t port;
        Require(Parse("10.77.42.1", host, port, true) && !Parse("10.77.42.2", host, port, true)
                && !Parse("10.77.42.1:80", host, port, true), "Hub not pinned");
    });
    test("LAN address and saved account isolation", [&] {
#ifdef _WIN32
        _putenv_s("C2_LAN_PICKER", "1");
#else
        setenv("C2_LAN_PICKER", "1", 1);
#endif
        auto dir = root / "picker";
        auto backend = CreateServerBackend(dir);
        Require(backend->lan_picker() && backend->lan_address().empty(), "Unexpected server on first launch");
        for (auto text : {"", "http://10.0.0.1", "10.0.0.1/path", "10.0.1", "10.0.0.1:0", "8.8.8.8",
                          "10.0.0.1:65536", "10.0.0.01", "172.32.1.1", "10.0.0.1:8x", "192.168.0.256"})
            Require(!backend->SetLanAddress(text).empty(), "Bad address accepted");
        auto one = dir / "servers" / "10.1.2.3-51428";
        std::filesystem::create_directories(one);
        auto account = ProfileJson(); account["server"] = "http://10.1.2.3:51428"; account["token"] = "token-a";
        std::ofstream(one / "account.json") << account;
        Require(backend->SetLanAddress("10.1.2.3").empty() && !backend->remembered_gamertag().empty(), "Saved account missed");
        Require(backend->SetLanAddress("172.16.0.2:55555").empty() && backend->remembered_gamertag().empty() &&
                backend->Snapshot().token.empty(), "Account leaked");
        backend = CreateServerBackend(dir);
        Require(backend->lan_address() == "172.16.0.2:55555", "Server not saved");
        Require(backend->SetLanAddress("10.1.2.3").empty(), "Server switch failed");
        backend->SetMultiplayerActive(false);
        Require(!backend->SetLanAddress("10.0.0.5").empty(), "Changed servers while signed in");
    });
    std::printf("Backend ordering: %d passed, %d failed; no network used.\n", passed, failed);
    return failed ? 1 : 0;
}
