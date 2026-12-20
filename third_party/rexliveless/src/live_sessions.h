#pragma once
// Xbox LIVE sessions and invites (live_sessions.cpp).

#include <cstdint>
#include <string>
#include <vector>

namespace rexglue_guide::sessions {

enum class Screen { Offline, Menu, Browser, SoloLobby, SharedLobby, Unobserved };
// The title tears down the front end before calling XSessionCreate. A missing
// menu during this interval is different from actually returning to Main.
class MenuTransition {
 public:
  Screen Advance(Screen observed, double now, bool session) {
    if (observed == Screen::Unobserved) {
      // Do not keep polling friend listings once the results have disappeared.
      if (!session && now >= last_menu_ && now - last_menu_ < 45.0) return Screen::Menu;
      observed = Screen::Offline;
    }
    last_menu_ = !session && (observed == Screen::Menu || observed == Screen::Browser) ? now : -100.0;
    return observed;
  }
 private:
  double last_menu_ = -100.0;
};
void SetScreen(Screen screen, bool menu_visible = false);
bool MenuVisible();
Screen CurrentScreen();
enum class SoloState { Protected, Waiting, Warn, Expired };
// Uses monotonic seconds. Only a verified, single-member waiting lobby qualifies.
SoloState CheckSoloLobby(double now);
void ClearDirectory();

// Nonblocking focus-pause check for hosts and joiners, including the lobby.
bool HasActiveSession();
// The title can no longer delete LIVE sessions after signing out.
void OnSignOut();

// Hex session id of the LIVE session this title hosts, or empty.
std::string HostedSessionId();
// Called after managed runtime work has joined, before a new title lifecycle.
void Reset();

// Fetches the invited session and tells the title an invite was accepted
// (XN_LIVE_INVITE_ACCEPTED); it then reads it with XInviteGetAcceptedInfo.
bool AcceptInvite(const std::string& session_id, uint64_t inviter, std::string* error);

// XInviteGetAcceptedInfo (XLiveBase 0x58023) with its marshaled arguments.
bool FillAcceptedInvite(uint32_t args_ptr);

// QoS data a host answers probes for its session with (XNetQosListen), keyed
// by XNKID. Joiners read it with XNetQosLookup; some titles need it to join
// from an invite. Listener state is independent of optional data. Publications
// are serialized with session mutation; Fetch blocks briefly.
uint32_t PublishQos(const uint8_t kid[8], std::vector<uint8_t> data, uint32_t flags);
bool FetchQos(const uint8_t kid[8], std::vector<uint8_t>* data);

// The session a friend (by XUID) hosts in this title that friends may join
// through presence, for the friends list's join state: its XNKID, or false.
// Answers from a list refreshed in the background, so it never waits.
bool FriendJoinableSession(uint64_t xuid, uint8_t kid[8]);
// Only the visible Friends page requests a background refresh.
void RefreshFriendSessions();

// The gamertag of a player hosting a session of this title, from the same
// list; empty when not known.
std::string HostGamertag(uint64_t xuid);

}  // namespace rexglue_guide::sessions
