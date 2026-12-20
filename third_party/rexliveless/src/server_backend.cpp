// Direct connections keep the original account flow. The Windows multiplayer
// adapter stores its HTTPS session separately and never saves relay tickets.

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <nlohmann/json.hpp>

#include "remember.h"
#include "assets.h"
#include "backend.h"
#include "http.h"
#include "lan_mode.h"
#include "log.h"

namespace rexglue_guide::sessions { uint64_t AbsentThrough(); }
namespace rexglue_guide {
namespace {

using json = nlohmann::json;

constexpr double kSyncInterval = 3.0;
// Syncs that may fail in a row (a slow or dropped request over the internet)
// before the Guide says the connection is lost.
constexpr int kSyncFailuresBeforeLost = 3;
// Override with REXLIVELESS_SERVER=http(s)://host:port.
constexpr const char* kDefaultServer = "https://rexliveless.xyz";
constexpr const char* kDefaultHost = "rexliveless.xyz";

uint64_t ParseXuid(const json& j) {
  if (!j.is_string()) return 0;
  const auto text = j.get<std::string>();
  uint64_t value = 0;
  const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value, 16);
  return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() ? value : 0;
}

Profile ParseProfile(const json& j) {
  Profile p;
  p.gamertag = j.value("gamertag", "");
  p.xuid = ParseXuid(j.value("xuid", json()));
  p.gamerpic = j.value("gamerpic", 0);
  p.gamerscore = j.value("gamerscore", 0u);
  p.motto = j.value("motto", "");
  for (const json& platform : j.value("platforms", json::array())) {
    if (platform.is_string()) p.platforms.push_back(platform.get<std::string>());
  }
  return p;
}

// A gamertag (letters, digits, spaces) as a path segment.
std::string PathSegment(const std::string& s) {
  std::string out;
  for (char c : s) out += c == ' ' ? std::string("%20") : std::string(1, c);
  return out;
}

std::string ErrorOf(const http::Response& r) {
  if (r.status == 0) return r.error.empty() ? "Can't reach the RexLiveless server." : r.error;
  try {
    const json j = json::parse(r.body);
    if (j.contains("error")) return j["error"].get<std::string>();
  } catch (...) {
  }
  return "The RexLiveless server had a problem (" + std::to_string(r.status) + ").";
}

NotificationKind KindOf(const std::string& kind) {
  if (kind == "invite") return NotificationKind::kInvite;
  if (kind == "crate") return NotificationKind::kCrate;
  if (kind == "blueprint") return NotificationKind::kBlueprint;
  if (kind == "friend_request") return NotificationKind::kFriendRequest;
  if (kind == "friend_accepted") return NotificationKind::kFriendOnline;
  return NotificationKind::kSystem;
}

class ServerBackend final : public Backend {
 public:
  explicit ServerBackend(std::filesystem::path data_dir)
      : account_path_(data_dir / "account.json"),
        gamerpic_dir_(data_dir / "gamerpics"),
        theme_dir_(data_dir / "themes"),
        title_dir_(data_dir / "titles"),
        game_gamerpic_dir_(data_dir / "game_gamerpics"),
        achievement_icon_dir_(data_dir / "achievement_icons") {
    if (lan_mode::Picker()) {
      lan_root_ = data_dir;
      std::string saved;
      if (lan_mode::Hub()) saved = "10.77.42.1";
      else std::getline(std::ifstream(data_dir / "lan-server.txt"), saved);
      if (!saved.empty()) SelectLan(saved, false);
      return;
    }
    const char* env = std::getenv("REXLIVELESS_SERVER");
    server_url_ = env && *env ? env : kDefaultServer;
    http::ParseUrl(server_url_, &endpoint_);
    LoadAccount();
    // Account activation waits for an explicit sign-in from the Guide.
  }

  void SetMultiplayerActive(bool enabled) override {
    if (scoped_ && service_enabled_ == enabled) return;
    // The game must observe a signed-out player to unwind the multiplayer
    // screens. Restore the same local identity only once it has left them.
    if ((!scoped_ || (!enabled && restore_after_idle_)) && !token_.empty() && !signed_in_) {
      me_ = remembered_;
      signed_in_ = true;
    }
    scoped_ = true;
    service_enabled_ = enabled;
    if (enabled) {
      worker_.SetEnabled(true);
      images_.SetEnabled(true);
      next_sync_ = 0;
    } else {
      CancelRequests();
      const bool local = signed_in_;
      const Profile profile = me_;
      ClearSession();
      signed_in_ = local;
      if (local) me_ = profile;
    }
    PublishSnapshot();
  }

  void ExpireSoloLobby() override {
    CancelRequests();
    ClearSession();
    restore_after_idle_ = scoped_;
    PublishSnapshot();
    if (!scoped_ && on_notification) on_notification({.text = "Lobby closed after 5 minutes alone. Your profile is saved."});
  }

  void Update(double now) override {
    if (lan_picker() && server_url_.empty()) return;
    if (!service_enabled_) return;
    now_ = now;
    worker_.Pump();
    images_.Pump();
    if (scoped_ && !signed_in_) return;
    if (signed_in_ && !authentication_pending_ && !sync_in_flight_) {
      if (now >= next_sync_ ||
          (endpoint_.host=="127.0.0.1" && std::getenv("BLOODSHOT_LOGIN_NONCE") &&
           retirement_.Due(now, connected_ && !failed_syncs_))) Sync();
    }
    if (scoped_ && !connected_) return;
    PumpGameGamerpics();
    if (!gamerpics_listed_) ListGamerpics();
    if (!themes_listed_) ListThemes();
    if (!titles_listed_) ListTitles();
  }

  bool CheckIdle(double now, bool activity, bool protected_session, bool paused = false) override {
    if ((scoped_ && !service_enabled_) || !signed_in_ || authentication_pending_ || protected_session ||
        (!scoped_ && (!idle_seconds_ || !connected_))) {
      idle_since_ = -1;
      warned_ = false;
      return false;
    }
    // A key or mouse movement on restore cannot revive an expired connection,
    // even if the process was suspended for the entire timeout.
    const int limit = scoped_ ? 300 : idle_seconds_;
    if (idle_since_ < 0 || now < idle_since_ || (activity && now - idle_since_ <= limit)) {
      idle_since_ = now;
      warned_ = false;
      return false;
    }
    const double remaining = limit - (now - idle_since_);
    if (remaining <= 0) {
      // No logout request: the saved token remains usable. Ignore late replies
      // from this session, including a sync completing on the timeout frame.
      RG_INFO("RexLiveless idle timeout after {} seconds (paused={})", limit, paused);
      CancelRequests();
      ClearSession();
      restore_after_idle_ = scoped_;
      PublishSnapshot();
      if (!scoped_ && on_notification) on_notification({.text = "Idle. Select your saved profile to reconnect."});
      return true;
    }
    if (!paused && !warned_ && remaining <= 30) {
      warned_ = true;
      RG_INFO("RexLiveless idle warning ({} seconds remaining)", int(remaining + 0.5));
      if (on_notification) on_notification({.text = kIdleWarning});
    }
    return false;
  }

  bool signed_in() const override { return signed_in_; }
  const Profile& me() const override { return me_; }
  bool ManagedAdapter() const {
    const char* nonce = std::getenv("BLOODSHOT_LOGIN_NONCE");
    return lan_picker() && nonce && *nonce;
  }
  std::string remembered_gamertag() const override {
    if (ManagedAdapter()) return saved_name_;
    return token_.empty() ? "" : remembered_.gamertag;
  }
  int remembered_gamerpic() const override { return remembered_.gamerpic; }

  // RexLiveless credentials stay inside the native HTTPS client. The local
  // game adapter only receives a display name, picture index and launch nonce.
  void IdentityRequest(std::string path, json body, std::string saved, Callback done) {
    if (!service_enabled_ || !ManagedAdapter() || endpoint_.host!="127.0.0.1" || endpoint_.tls)
      return done({false, "Open Multiplayer through Play Multiplayer.cmd first."});
    InvalidateAccountRequests();
    authentication_pending_=true;
    const auto generation=account_generation_;
    worker_.Post({kDefaultHost,443,true}, "POST", path, body.dump(), saved,
      [this, generation, saved, done](const http::Response& r) {
        if(generation!=account_generation_) return;
        if(r.status!=200) {
          authentication_pending_=false;
          if(!saved.empty() && (r.status==401 || r.status==403)) {
            saved_login::clear(saved_login::file());
            saved_name_.clear();
            return done({false,"Session expired. Sign in with your existing RexLiveless profile."});
          }
          return done({false,ErrorOf(r)});
        }
        std::string session;
        Profile profile;
        try {
          auto j=json::parse(r.body);
          session=saved.empty()?j.at("token").get<std::string>():saved;
          profile=ParseProfile(j.at(saved.empty()?"profile":"me"));
          if(session.empty() || session.size()>8192 || session.find_first_of("\r\n")!=std::string::npos ||
              !profile.xuid || !ValidateGamertag(profile.gamertag).empty()) throw std::runtime_error("profile");
        } catch(...) {
          authentication_pending_=false;
          return done({false,"Could not verify the RexLiveless profile."});
        }
        auto name=profile.gamertag;
        if(saved.empty()) {
          saved_login::clear(saved_login::file());
          saved_name_.clear();
          if(saved_login::save(saved_login::file(),json{{"name",name},{"token",session}}.dump()))
            saved_name_=name;
        }
        json local={{"gamertag",name},{"gamerpic",profile.gamerpic}};
        worker_.Post(endpoint_,"POST","/local/join",local.dump(),std::getenv("BLOODSHOT_LOGIN_NONCE"),
          [this,generation,session,done](const http::Response& reply){
            if(generation!=account_generation_) return;
            FinishLogin(reply,[this,session,done](const Result& result){
              if(result.ok) picture_session_=session;
              done(result);
            });
          });
      });
  }

  void CreateAccount(const std::string& name,const std::string& password,int pic,Callback done) override {
    if (!ManagedAdapter()) return DirectCreateAccount(name, password, pic, done);
    IdentityRequest("/api/account/create",{{"gamertag",name},{"password",password},{"gamerpic",pic}}, {},done);
  }

  void SignIn(const std::string& name,const std::string& password,Callback done) override {
    if (!ManagedAdapter()) return DirectSignIn(name, password, done);
    IdentityRequest("/api/account/login",{{"gamertag",name},{"password",password}}, {},done);
  }

  void SignInRemembered(Callback done) override {
    if (!ManagedAdapter()) return DirectSignInRemembered(done);
    std::string token;
    try {
      auto j=json::parse(saved_login::load(saved_login::file()));
      if(!saved_name_.empty() && j.at("name")==saved_name_) token=j.at("token").get<std::string>();
    } catch(...) {}
    if(token.empty()) {
      saved_name_.clear();
      return done({false,"Sign in again with your existing account."});
    }
    IdentityRequest("/api/sync",SyncBody(),token,done);
  }

  void SignOut() override {
    if (!ManagedAdapter()) return DirectSignOut();
    saved_login::clear(saved_login::file());
    saved_name_.clear();
    DisconnectRelay();
  }

  // A local relay ticket can expire independently of the HTTPS identity.
  void DisconnectRelay() {
    picture_session_.clear();
    InvalidateAccountRequests();
    if(!token_.empty()) worker_.Post(endpoint_,"POST","/local/leave","{}",token_,nullptr);
    token_.clear();
    remembered_={};
    ClearSession();
    PublishSnapshot();
  }


  // Never send the account credential to the local relay or use a relay
  // ticket for an account operation.
  std::string picture_session_;
  bool picture_pending_=false;

  void PictureNotice(const char* text) {
    if(on_notification) on_notification({.text=text});
  }

  void SetGamerpic(int pic) override {
    if (!ManagedAdapter()) return DirectSetGamerpic(pic);
    if(pic<0 || pic>=assets::kGamerpicCount)
      return PictureNotice("Choose a built-in gamerpic.");
    if(!signed_in_ || !service_enabled_ || picture_session_.empty())
      return PictureNotice("Sign in to RexLiveless before changing your gamerpic.");
    if(picture_pending_) return PictureNotice("Still saving your previous gamerpic. Try again shortly.");
    picture_pending_=true;
    const auto generation=account_generation_;
    const json change={{"gamerpic",pic}};
    worker_.Post({kDefaultHost,443,true},"POST","/api/profile",change.dump(),picture_session_,
      [this,generation,pic,change](const http::Response& r) {
        if(generation!=account_generation_) return;
        picture_pending_=false;
        if(r.status==401 || r.status==403) {
          picture_session_.clear();
          return PictureNotice("Gamerpic not saved. Sign out and sign back in to RexLiveless.");
        }
        if(r.status!=200 && r.status!=204)
          return PictureNotice("Could not confirm your gamerpic. Check your connection and try again.");
        if(r.status==200 && !r.body.empty()) {
          const auto j=json::parse(r.body,nullptr,false);
          if(!j.is_object() || j.contains("error") ||
             (j.contains("profile") && (!j["profile"].is_object() ||
               !j["profile"].contains("gamerpic") || j["profile"]["gamerpic"]!=pic)))
            return PictureNotice("Gamerpic not confirmed. Sign in again to refresh your picture.");
        }
        picture_pending_=true;
        Post("POST","/api/profile",change,[this,pic](const http::Response& reply) {
          picture_pending_=false;
          if(reply.status!=200)
            return PictureNotice("Gamerpic saved online. Sign in again to refresh this PC.");
          me_.gamerpic=remembered_.gamerpic=pic;
          PublishSnapshot();
          PictureNotice("Gamerpic saved to RexLiveless.");
        });
      });
  }

  void SetMotto(const std::string& motto) override {
    me_.motto = motto;
    Post("POST", "/api/profile", {{"motto", motto}}, nullptr);
  }

  const std::vector<Friend>& friends() const override { return friends_; }
  const std::vector<FriendRequest>& friend_requests() const override { return requests_; }

  void SendFriendRequest(const std::string& gamertag, Callback done) override {
    Post("POST", "/api/friends/request", {{"gamertag", gamertag}}, [this, done](const http::Response& r) {
      if (r.status != 200) return done({false, ErrorOf(r)});
      SyncSoon();
      done({});
    });
  }

  void AnswerFriendRequest(const std::string& gamertag, bool accept) override {
    std::erase_if(requests_, [&](const FriendRequest& f) { return f.from.gamertag == gamertag; });
    std::erase_if(notifications_, [&](const Notification& n) {
      return n.kind == NotificationKind::kFriendRequest && n.from == gamertag;
    });
    Post("POST", "/api/friends/answer", {{"gamertag", gamertag}, {"accept", accept}},
         [this](const http::Response&) { SyncSoon(); });
  }

  void RemoveFriend(const std::string& gamertag) override {
    std::erase_if(friends_, [&](const Friend& f) { return f.profile.gamertag == gamertag; });
    PublishSnapshot();
    Post("POST", "/api/friends/remove", {{"gamertag", gamertag}}, [this](const http::Response&) { SyncSoon(); });
  }

  void SendInvite(const std::string& gamertag, const std::string& session_id, Callback done) override {
    Post("POST", "/api/invites", {{"to", gamertag}, {"session_id", session_id}, {"title_id", title_id_}},
         [done](const http::Response& r) {
           if (done) done(r.status == 200 ? Result{} : Result{false, ErrorOf(r)});
         });
  }

  const std::vector<Notification>& notifications() const override { return notifications_; }

  void MarkRead(uint64_t id) override {
    for (auto& n : notifications_) {
      if (n.id == id) n.unread = false;
    }
    Post("POST", "/api/notifications/read", {{"id", id}}, nullptr);
  }

  void Dismiss(uint64_t id) override {
    std::erase_if(notifications_, [&](const Notification& n) { return n.id == id; });
    Post("POST", "/api/notifications/dismiss", {{"id", id}}, nullptr);
  }

  void SetTitle(const std::string& title_id, const std::string& presence) override {
    title_id_ = title_id;
    presence_ = presence;
  }

  void ReportAchievements(const std::string& title_id, const std::vector<AchievementRecord>& unlocked) override {
    if (!signed_in_ || !connected_ || achievements_in_flight_) return;
    // Unlocks are stored per install, not per account. The first account
    // signed in here owns everything already unlocked; any other account only
    // gets what was unlocked after it first signed in on this install.
    const int64_t since = AchievementsSince(me_.xuid);
    json list = json::array();
    std::vector<uint32_t> ids;
    for (const auto& a : unlocked) {
      if (reported_.count(a.id)) continue;
      if (a.unlocked < since) {
        reported_.insert(a.id);
        continue;
      }
      list.push_back({{"id", a.id}, {"gamerscore", a.gamerscore}, {"label", a.label}, {"unlocked", a.unlocked}});
      ids.push_back(a.id);
    }
    if (list.empty()) return;
    achievements_in_flight_ = true;
    Post("POST", "/api/achievements", {{"title_id", title_id}, {"achievements", list}},
         [this, ids](const http::Response& r) {
           achievements_in_flight_ = false;
           if (r.status != 200) return;
           reported_.insert(ids.begin(), ids.end());
           try {
             me_.gamerscore = json::parse(r.body).value("gamerscore", me_.gamerscore);
           } catch (...) {
           }
         });
  }

  const std::vector<Message>& messages() const override { return messages_; }

  void SendTextMessage(const std::string& gamertag, const std::string& text, Callback done) override {
    Post("POST", "/api/messages", {{"to", gamertag}, {"text", text}}, [this, done](const http::Response& r) {
      if (r.status != 200) return done({false, ErrorOf(r)});
      SyncSoon();
      done({});
    });
  }

  void MarkConversationRead(const std::string& gamertag) override {
    bool any = false;
    for (auto& m : messages_) {
      any |= m.unread && m.with == gamertag;
      if (m.with == gamertag) m.unread = false;
    }
    if (any) Post("POST", "/api/messages/read", {{"with", gamertag}}, nullptr);
  }

  std::vector<int> gamerpic_choices() const override {
    std::vector<int> choices;
    for (int i = 0; i < assets::kGamerpicCount; ++i) choices.push_back(i);
    if (own_photo_) choices.push_back(own_photo_);
    choices.insert(choices.end(), server_gamerpics_.begin(), server_gamerpics_.end());
    return choices;
  }

  void UploadPhoto(std::string png, Callback done) override {
    PostAccount("PUT", "/api/profile/photo", png,
                 [this, png, done](const http::Response& r) {
                   if (r.status != 200) return done({false, ErrorOf(r)});
                   std::string note;  // e.g. others see it once an admin trusts the account
                   try {
                     const json j = json::parse(r.body);
                     note = j.value("note", "");
                     const int gamerpic = j.value("gamerpic", 0);
                     gamerpic_png_[gamerpic] = png;
                     std::error_code ec;
                     std::filesystem::create_directories(gamerpic_dir_, ec);
                     std::ofstream(gamerpic_dir_ / (std::to_string(gamerpic) + ".png"), std::ios::binary | std::ios::trunc) << png;
                     own_photo_ = gamerpic;
                     me_.gamerpic = remembered_.gamerpic = gamerpic;
                     SaveAccount();
                     PublishSnapshot();
                   } catch (...) {
                   }
                   done({.note = note});
                 },
                 "image/png");
  }

  // Server gamerpics are kept in <data dir>/gamerpics/<number>.png; a number
  // never changes picture, so the copy there never goes stale.
  std::string ServerGamerpic(int gamerpic) override {
    if (gamerpic < kFirstServerGamerpic) return {};
    if (auto it = gamerpic_png_.find(gamerpic); it != gamerpic_png_.end()) return it->second;
    const auto path = gamerpic_dir_ / (std::to_string(gamerpic) + ".png");
    if (std::ifstream file(path, std::ios::binary); file) {
      std::string png((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
      if (!png.empty()) return gamerpic_png_[gamerpic] = std::move(png);
    }
    if (service_enabled_ && now_ >= gamerpic_retry_after_[gamerpic] && gamerpic_requested_.insert(gamerpic).second) {
      // Signed in: a player's own photo is only theirs to see until an admin
      // trusts them.
      worker_.Post(endpoint_, "GET", "/api/gamerpics/" + std::to_string(gamerpic), "", token_,
                   [this, gamerpic, path](const http::Response& r) {
                     if (r.status != 200 || r.body.empty()) {
                       gamerpic_requested_.erase(gamerpic);
                       gamerpic_retry_after_[gamerpic] = now_ + 60;
                       return;
                     }
                     std::error_code ec;
                     std::filesystem::create_directories(gamerpic_dir_, ec);
                     std::ofstream(path, std::ios::binary | std::ios::trunc) << r.body;
                     gamerpic_png_[gamerpic] = r.body;
                   });
    }
    return {};
  }

  const std::vector<ServerTheme>& themes() const override { return themes_; }
  bool themes_ready() const override { return !themes_version_.empty(); }
  int theme_quota() const override { return signed_in_ ? theme_quota_ : 0; }

  void SaveTheme(int id, const std::string& name, const std::string& data, bool nsfw,
                 std::function<void(const Result&, int)> done) override {
    json body = {{"name", name}, {"nsfw", nsfw}};
    try {
      body["data"] = json::parse(data);
    } catch (...) {
      return done({false, "That theme couldn't be read."}, 0);
    }
    Post("POST", id ? "/api/themes/" + std::to_string(id) : "/api/themes", body, [this, done](const http::Response& r) {
      if (r.status != 200) return done({false, ErrorOf(r)}, 0);
      done({}, StoreTheme(r.body));
    });
  }

  void SetThemeImage(int id, std::string image, Callback done) override {
    const std::string path = "/api/themes/" + std::to_string(id) + "/image";
    auto finish = [this, done](const http::Response& r) {
      if (r.status != 200) return done({false, ErrorOf(r)});
      StoreTheme(r.body);
      done({});
    };
    if (image.empty()) {
      PostAccount("DELETE", path, "", finish);
    } else {
      const bool png = image.size() > 4 && image.compare(1, 3, "PNG") == 0;
      PostAccount("PUT", path, std::move(image), finish, png ? "image/png" : "image/jpeg");
    }
  }

  void LikeTheme(int id, bool like, Callback done) override {
    Post("POST", "/api/themes/" + std::to_string(id) + "/like", {{"like", like}}, [this, done](const http::Response& r) {
      if (r.status != 200) return done({false, ErrorOf(r)});
      StoreTheme(r.body);
      done({});
    });
  }

  void SetThemeInUse(int id) override { theme_in_use_ = id; }

  void DeleteTheme(int id, Callback done) override {
    PostAccount("DELETE", "/api/themes/" + std::to_string(id), "", [this, id, done](const http::Response& r) {
      if (r.status != 200) return done({false, ErrorOf(r)});
      std::erase_if(themes_, [id](const ServerTheme& t) { return t.id == id; });
      done({});
    });
  }

  // Kept in <data dir>/themes/<id>_<updated>.img: a change to the theme is a
  // new file.
  std::string ThemeImage(int id, int64_t updated) override {
    const std::string name = std::to_string(id) + "_" + std::to_string(updated);
    if (auto it = theme_images_.find(name); it != theme_images_.end()) return it->second;
    const auto path = theme_dir_ / (name + ".img");
    if (std::ifstream file(path, std::ios::binary); file) {
      std::string image((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
      if (!image.empty()) return theme_images_[name] = std::move(image);
    }
    if (service_enabled_ && theme_images_requested_.insert(name).second) {
      const std::string url = "/api/themes/" + std::to_string(id) + "/image?v=" + std::to_string(updated);
      worker_.Post(endpoint_, "GET", url, "", "", [this, name, path](const http::Response& r) {
        if (r.status != 200 || r.body.empty()) return;  // not asked again: the picture is gone
        std::error_code ec;
        std::filesystem::create_directories(theme_dir_, ec);
        std::ofstream(path, std::ios::binary | std::ios::trunc) << r.body;
        theme_images_[name] = r.body;
      });
    }
    return {};
  }

  const TitleInfo* title(const std::string& title_id) const override {
    auto it = titles_.find(title_id);
    return it == titles_.end() ? nullptr : &it->second;
  }

  // Kept in <data dir>/titles/<id>_<version>.img, as theme pictures are.
  std::string TitleIcon(const std::string& title_id, int64_t version) override {
    if (!version) return {};
    const std::string name = title_id + "_" + std::to_string(version);
    if (auto it = title_icons_.find(name); it != title_icons_.end()) return it->second;
    const auto path = title_dir_ / (name + ".img");
    if (std::ifstream file(path, std::ios::binary); file) {
      std::string image((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
      if (!image.empty()) return title_icons_[name] = std::move(image);
    }
    if (service_enabled_ && title_icons_requested_.insert(name).second) {
      const std::string url = "/api/titles/" + title_id + "/icon?v=" + std::to_string(version);
      worker_.Post(endpoint_, "GET", url, "", "", [this, name, path](const http::Response& r) {
        if (r.status != 200 || r.body.empty()) return;  // not asked again: the icon is gone
        std::error_code ec;
        std::filesystem::create_directories(title_dir_, ec);
        std::ofstream(path, std::ios::binary | std::ios::trunc) << r.body;
        title_icons_[name] = r.body;
      });
    }
    return {};
  }

  void ReportTitleInfo(const std::string& title_id, const std::string& name, uint32_t achievements_total,
                       uint32_t gamerscore_total, const std::map<uint32_t, std::string>& boards) override {
    if (!signed_in_ || !connected_ || title_reported_ == title_id || title_report_in_flight_) return;
    json board_names = json::object();
    for (const auto& [id, board] : boards) board_names[std::to_string(id)] = board;
    title_report_in_flight_ = true;
    Post("POST", "/api/titles/" + title_id + "/report",
         {{"name", name}, {"achievements_total", achievements_total}, {"gamerscore_total", gamerscore_total},
          {"boards", board_names}},
         [this, title_id](const http::Response& r) {
           title_report_in_flight_ = false;
           if (r.status != 200) return;
           title_reported_ = title_id;
           try {
             const TitleInfo t = ParseTitle(json::parse(r.body).at("title"));
             titles_[t.title_id] = t;
           } catch (...) {
           }
         });
  }

  void PlayerGames(const std::string& gamertag, std::function<void(const Result&, std::vector<PlayedGame>)> done) override {
    PostAccount("GET", "/api/users/" + PathSegment(gamertag) + "/games", "", [done](const http::Response& r) {
      if (r.status != 200) return done({false, ErrorOf(r)}, {});
      std::vector<PlayedGame> games;
      try {
        for (const json& g : json::parse(r.body).value("games", json::array())) {
          games.push_back({.title_id = g.value("title_id", ""),
                           .name = g.value("name", ""),
                           .icon = g.value("icon", int64_t(0)),
                           .last_played = g.value("last_played", int64_t(0)),
                           .achievements = g.value("achievements", 0u),
                           .achievements_total = g.value("achievements_total", 0u),
                           .gamerscore = g.value("gamerscore", 0u),
                           .gamerscore_total = g.value("gamerscore_total", 0u)});
        }
      } catch (...) {
        return done({false, "The server's answer couldn't be read."}, {});
      }
      done({}, std::move(games));
    });
  }

  void PlayerGame(const std::string& gamertag, const std::string& title_id,
                  std::function<void(const Result&, PlayedGameDetail)> done) override {
    const std::string path = "/api/users/" + PathSegment(gamertag) + "/games/" + title_id;
    PostAccount("GET", path, "", [done](const http::Response& r) {
      if (r.status != 200) return done({false, ErrorOf(r)}, {});
      PlayedGameDetail detail;
      try {
        const json j = json::parse(r.body);
        for (const json& a : j.value("achievements", json::array())) {
          detail.achievements.push_back({a.value("id", 0u), a.value("gamerscore", 0u), a.value("label", ""),
                                         a.value("unlocked", int64_t(0)), a.value("icon", int64_t(0))});
        }
        for (const json& b : j.value("boards", json::array())) {
          detail.boards.push_back({b.value("id", 0u), b.value("name", ""), b.value("rank", 0u), b.value("total", 0u),
                                   b.value("rating", 0.0)});
        }
      } catch (...) {
        return done({false, "The server's answer couldn't be read."}, {});
      }
      done({}, std::move(detail));
    });
  }

  const std::vector<GamerpicGame>* gamerpic_games(std::string* error) override {
    if (error) *error = gamerpic_games_error_;
    if (gamerpic_games_ready_) return &gamerpic_games_;
    // Asked again a while after a failure.
    if (!gamerpic_games_in_flight_ && signed_in_ && now_ - gamerpic_games_failed_at_ >= 15.0) {
      gamerpic_games_in_flight_ = true;
      PostAccount("GET", "/api/gamerpic-catalog", "", [this](const http::Response& r) {
        gamerpic_games_in_flight_ = false;
        try {
          if (r.status != 200) throw std::runtime_error(ErrorOf(r));
          std::vector<GamerpicGame> games;
          for (const json& g : json::parse(r.body).value("titles", json::array())) {
            games.push_back({g.value("id", ""), g.value("name", ""), g.value("count", 0)});
          }
          gamerpic_games_ = std::move(games);
          gamerpic_games_ready_ = true;
          gamerpic_games_error_.clear();
        } catch (const std::exception& e) {
          gamerpic_games_failed_at_ = now_;
          gamerpic_games_error_ = e.what();
        }
      });
    }
    return nullptr;
  }

  void GameGamerpics(const std::string& title_id,
                     std::function<void(const Result&, std::vector<std::string>)> done) override {
    PostAccount("GET", "/api/gamerpic-catalog/" + title_id, "", [done](const http::Response& r) {
      if (r.status != 200) return done({false, ErrorOf(r)}, {});
      std::vector<std::string> ids;
      try {
        for (const json& id : json::parse(r.body).value("ids", json::array())) ids.push_back(id.get<std::string>());
      } catch (...) {
        return done({false, "The server's answer couldn't be read."}, {});
      }
      done({}, std::move(ids));
    });
  }

  // From the archive's CDN, kept in <data dir>/game_gamerpics/<title>_<id>.png
  // (a picture there never changes).
  std::string GameGamerpicImage(const std::string& title_id, const std::string& id, bool* missing, bool fetch) override {
    const std::string name = title_id + "_" + id;
    if (missing) *missing = game_gamerpic_missing_.count(name) > 0;
    if (auto it = game_gamerpic_png_.find(name); it != game_gamerpic_png_.end()) return it->second;
    const auto path = game_gamerpic_dir_ / (name + ".png");
    if (std::ifstream file(path, std::ios::binary); file) {
      std::string png((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
      if (!png.empty()) return game_gamerpic_png_[name] = std::move(png);
    }
    if (!service_enabled_ || !fetch || game_gamerpic_missing_.count(name) || game_gamerpic_requested_.count(name)) return {};
    if (auto it = game_gamerpic_retry_at_.find(name); it != game_gamerpic_retry_at_.end() && now_ < it->second) return {};
    // Wanted (PumpGameGamerpics sends for it).
    game_gamerpic_wanted_[name] = {title_id, id, now_};
    return {};
  }

  void SetGameGamerpic(const std::string& title_id, const std::string& id, Callback done) override {
    Post("POST", "/api/profile/game-gamerpic", {{"title_id", title_id}, {"id", id}}, [this, done](const http::Response& r) {
      if (r.status != 200) return done({false, ErrorOf(r)});
      try {
        me_.gamerpic = json::parse(r.body).at("profile").value("gamerpic", me_.gamerpic);
      } catch (...) {
      }
      SaveAccount();
      PublishSnapshot();
      done({});
    });
  }

  bool is_admin() const override { return signed_in_ && is_admin_; }

  void AchievementIconIds(const std::string& title_id,
                          std::function<void(const Result&, std::vector<uint32_t>)> done) override {
    worker_.Post(endpoint_, "GET", "/api/titles/" + title_id + "/achievement-icons", "", "",
                 [done](const http::Response& r) {
                   if (r.status != 200) return done({false, ErrorOf(r)}, {});
                   std::vector<uint32_t> ids;
                   try {
                     for (const auto& [id, version] : json::parse(r.body).value("icons", json::object()).items()) {
                       ids.push_back(uint32_t(std::strtoul(id.c_str(), nullptr, 10)));
                     }
                   } catch (...) {
                     return done({false, "The server's answer couldn't be read."}, {});
                   }
                   done({}, std::move(ids));
                 });
  }

  void UploadAchievementIcon(const std::string& title_id, uint32_t id, std::string image, Callback done) override {
    const bool png = image.size() > 4 && image.compare(1, 3, "PNG") == 0;
    PostAccount("PUT", "/api/titles/" + title_id + "/achievements/" + std::to_string(id) + "/icon",
                 std::move(image),
                 [done](const http::Response& r) {
                   if (done) done(r.status == 200 ? Result{} : Result{false, ErrorOf(r)});
                 },
                 png ? "image/png" : "image/jpeg");
  }

  // Kept in <data dir>/achievement_icons/<title>_<id>_<version>.img.
  std::string AchievementIconImage(const std::string& title_id, uint32_t id, int64_t version) override {
    if (!version) return {};
    const std::string name = title_id + "_" + std::to_string(id) + "_" + std::to_string(version);
    if (auto it = achievement_icons_.find(name); it != achievement_icons_.end()) return it->second;
    const auto path = achievement_icon_dir_ / (name + ".img");
    if (std::ifstream file(path, std::ios::binary); file) {
      std::string image((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
      if (!image.empty()) return achievement_icons_[name] = std::move(image);
    }
    if (service_enabled_ && achievement_icons_requested_.insert(name).second) {
      const std::string url = "/api/titles/" + title_id + "/achievements/" + std::to_string(id) + "/icon?v=" +
                              std::to_string(version);
      images_.Post(endpoint_, "GET", url, "", "", [this, name, path](const http::Response& r) {
        if (r.status != 200 || r.body.empty()) return;  // not asked again: the icon is gone
        std::error_code ec;
        std::filesystem::create_directories(achievement_icon_dir_, ec);
        std::ofstream(path, std::ios::binary | std::ios::trunc) << r.body;
        achievement_icons_[name] = r.body;
      });
    }
    return {};
  }

  bool connected() const override { return connected_; }
  bool lan_picker() const override { return !lan_root_.empty(); }
  std::string lan_address() const override {
    return lan_picker() && !server_url_.empty() ? server_url_.substr(7) : "";
  }
  std::string SetLanAddress(const std::string& address) override {
    if (ManagedAdapter() || signed_in_) return "The multiplayer adapter manages its own address.";
    return SelectLan(address, true);
  }
  std::string server_name() const override { return "RexLiveless (" + endpoint_.host + ":" + std::to_string(endpoint_.port) + ")"; }
  std::string unofficial_server() const override {
    if (lan_picker() && server_url_.empty()) return "";
    // Play Multiplayer connects through its own local transport. Keep the
    // warning for alternative servers, including manually selected LAN hosts.
    if (ManagedAdapter() && endpoint_.host == "127.0.0.1" && !endpoint_.tls) return "";
    // By host, so REXLIVELESS_SERVER naming the real server another way
    // (a trailing slash, its port) doesn't count.
    std::string host = endpoint_.host;
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return host == kDefaultHost ? "" : endpoint_.host + ":" + std::to_string(endpoint_.port);
  }

  LiveSnapshot Snapshot() const override {
    std::lock_guard lock(snapshot_mutex_);
    return snapshot_;
  }

  PacketIdentity NetworkIdentity() const override {
    std::lock_guard lock(snapshot_mutex_);
    return {snapshot_.token.empty() ? 0 : snapshot_.me.xuid, snapshot_.public_ip};
  }

 private:
  std::string SelectLan(const std::string& text, bool save) {
    http::Endpoint next;
    if (!lan_mode::Parse(text, next.host, next.port, lan_mode::Hub()))
      return lan_mode::Hub() ? "The invite test uses 10.77.42.1 only." :
             "Enter a private IPv4 address such as 192.168.1.25, optionally followed by :port.";
    const auto port = std::to_string(next.port);
    const auto address = next.host + ":" + port;
    if (save) {
      std::error_code ec;
      std::filesystem::create_directories(lan_root_, ec);
      std::ofstream out(lan_root_ / "lan-server.txt");
      if (ec || !(out << address << std::endl)) return "Could not save the server address.";
      CancelRequests();
    }
    ClearSession();
    token_.clear();
    remembered_ = {};
    endpoint_ = next;
    server_url_ = "http://" + address;
    account_path_ = lan_root_ / "servers" / (next.host + "-" + port) / "account.json";
    LoadAccount();
    if (save) PublishSnapshot();
    return {};
  }

  void ClearSession() {
    restore_after_idle_ = false;
    sync_tag_.clear();
    signed_in_ = false;
    connected_ = false;
    first_sync_ = true;
    me_ = {};
    friends_.clear();
    requests_.clear();
    notifications_.clear();
    messages_.clear();
    newest_notification_ = 0;
    newest_message_ = 0;
    own_photo_ = 0;
    failed_syncs_ = 0;
    idle_seconds_ = 0;
    idle_since_ = -1;
    warned_ = false;
    reported_.clear();
    public_ip_.clear();
    relay_key_.clear();
    xts_port_ = relay_port_ = 0;
    theme_quota_ = 0;
    is_admin_ = false;
  }

  void CancelRequests() {
    InvalidateAccountRequests();
    for (auto* worker : {&worker_, &images_}) {
      worker->SetEnabled(false);
      if (service_enabled_) worker->SetEnabled(true);
    }
    titles_in_flight_ = false;
    gamerpic_requested_.clear();
    game_gamerpic_requested_.clear();
    game_gamerpic_wanted_.clear();
    game_gamerpics_in_flight_ = 0;
    theme_images_requested_.clear();
    title_icons_requested_.clear();
    achievement_icons_requested_.clear();
  }

  void InvalidateAccountRequests() {
    ++account_generation_;
    picture_pending_=false;
    authentication_pending_ = false;
    gamerpic_games_in_flight_ = false;
    sync_in_flight_ = achievements_in_flight_ = title_report_in_flight_ = false;
    themes_in_flight_ = themes_listed_ = false;
    themes_version_.clear();
    for (auto& theme : themes_) theme.liked = false;
  }

  void PostAccount(const std::string& method, const std::string& path, std::string body,
                   http::Worker::Done done, const std::string& content_type = "application/json") {
    if (lan_picker() && server_url_.empty()) {
      if (done) done({.error = "Choose a LAN server first."});
      return;
    }
    if (!service_enabled_) {
      if (done) done({.error = "Open Multiplayer to connect."});
      return;
    }
    const uint64_t generation = account_generation_;
    worker_.Post(endpoint_, method, path, std::move(body), token_,
                 [this, generation, done = std::move(done)](const http::Response& response) {
                   if (generation == account_generation_ && done) done(response);
                 }, content_type);
  }

  void Post(const std::string& method, const std::string& path, const json& body,
            std::function<void(const http::Response&)> done) {
    PostAccount(method, path, body.dump(), std::move(done));
  }

  // SetTitle's presence is the game's name (for now).
  json SyncBody() const {
    json body = {{"presence", presence_},
            {"title_id", title_id_},
            {"title_name", presence_},
            {"theme_id", theme_in_use_},
            {"platform", ThisPlatform()}};
    const char* lan = std::getenv("C2_LAN_CLOCK");
    if (lan && std::strcmp(lan, "1") == 0) body["lan_v2"] = true;
    return body;
  }

  void Sync() {
    sync_in_flight_ = true;
    // Only the LAN server advertises sync_tag. A fresh login, failed request
    // or reconnect must always retrieve a complete snapshot.
    const bool conditional = connected_ && !first_sync_ && !failed_syncs_ && !sync_tag_.empty();
    auto body = conditional ? json{{"lan_v2", true}, {"if_sync", sync_tag_}} : SyncBody();
    if (endpoint_.host=="127.0.0.1" && std::getenv("BLOODSHOT_LOGIN_NONCE"))
      if (auto n=retirement_.Proof()) body["_c2_absent_through"]=n;
    Post("POST", "/api/sync", body, [this, conditional](const http::Response& r) {
      sync_in_flight_ = false;
      if (conditional && r.status == 204 && connected_ && !sync_tag_.empty()) {
        next_sync_ = now_ + sync_interval_;
        return;
      }
      if (r.status == 401 && signed_in_) {
        if (ManagedAdapter()) DisconnectRelay();
        else DirectSignOut();
        if (on_notification) on_notification({.text = "You were signed out. Please sign in again."});
        return;
      }
      if (r.status != 200 || !ApplySync(r.body)) {
        ++failed_syncs_;
        RG_WARN("RexLiveless: sync failed ({} {}), {} in a row", r.status, r.error, failed_syncs_);
        if (connected_ && failed_syncs_ >= kSyncFailuresBeforeLost) {
          if (on_notification) on_notification({.text = "Lost connection to RexLiveless."});
          connected_ = false;
          PublishSnapshot();
        }
        // Keep the first two retries quick. Avoid hammering a failed service
        // once the Guide has gone offline. Cap the delay at one minute.
        const int power = std::clamp(failed_syncs_ - kSyncFailuresBeforeLost + 1, 0, 6);
        next_sync_ = now_ + std::min(60, 1 << power);
        return;
      }
      failed_syncs_ = 0;
    });
  }

  void SyncSoon() { next_sync_ = std::min(next_sync_, now_ + 0.2); }

  void FinishLogin(const http::Response& r, const Callback& done) {
    authentication_pending_ = false;
    if (r.status != 200) return done({false, ErrorOf(r)});
    try {
      const json j = json::parse(r.body);
      auto token = j.at("token").get<std::string>();
      auto profile = ParseProfile(j.at("profile"));
      if (token.empty() || !profile.xuid || !ValidateGamertag(profile.gamertag).empty())
        throw std::runtime_error("Invalid account identity");
      InvalidateAccountRequests();
      ClearSession();
      token_ = std::move(token);
      me_ = std::move(profile);
    } catch (...) {
      return done({false, "The RexLiveless server sent a bad answer."});
    }
    remembered_ = me_;
    SaveAccount();
    signed_in_ = true;
    first_sync_ = true;
    reported_.clear();
    PublishSnapshot();
    Sync();
    done({});
  }

  bool ApplySync(const std::string& body) {
    // Parse the whole reply before publishing or persisting any account state.
    try {
      const json j = json::parse(body);
      if (!j.is_object()) return false;
      const auto list = [&](const char* key) {
        json value = j.value(key, json::array());
        if (!value.is_array()) throw std::runtime_error("Invalid sync list");
        return value;
      };
      Profile me = j.contains("me") ? ParseProfile(j["me"]) : me_;
      if (!me.xuid || me.xuid != me_.xuid || !ValidateGamertag(me.gamertag).empty()) return false;
      const auto public_ip = j.value("public_ip", "");
      const auto xts_port = j.value("xts_port", uint16_t(0));
      const auto relay_port = j.value("relay_port", uint16_t(0));
      const auto relay_key = j.value("relay_key", "");
      const int own_photo = j.value("photo", 0);
      const int theme_quota = j.value("theme_quota", 0);
      const bool is_admin = j.value("admin", false);
      const auto themes_version = j.value("themes_version", themes_version_);
      const auto titles_version = j.value("titles_version", titles_version_);
      std::vector<Notification> toasts;
      std::vector<Friend> friends;
      for (const json& f : list("friends")) {
        Friend fr;
        fr.profile = ParseProfile(f);
        fr.online = f.value("online", false);
        fr.status = f.value("presence", "");
        fr.title_id = f.value("title_id", "");
        fr.last_seen = f.value("last_seen", int64_t(0));
        if (fr.status.empty() && fr.online) fr.status = "Online";
        if (!first_sync_ && fr.online) {
          const auto old = std::find_if(friends_.begin(), friends_.end(),
                                      [&](const Friend& o) { return o.profile.xuid == fr.profile.xuid; });
          if (old != friends_.end() && !old->online)
            toasts.push_back({.kind = NotificationKind::kFriendOnline,
                              .from = fr.profile.gamertag, .from_xuid = fr.profile.xuid,
                              .from_gamerpic = fr.profile.gamerpic, .text = "is now online"});
        }
        friends.push_back(std::move(fr));
      }
      std::vector<FriendRequest> requests;
      for (const json& r : list("requests"))
        requests.push_back({ParseProfile(r), r.value("time", int64_t(0))});
      std::vector<Notification> notifications;
      uint64_t newest = newest_notification_;
      for (const json& n : list("notifications")) {
        Notification note;
        note.id = n.value("id", uint64_t(0));
        note.kind = KindOf(n.value("kind", ""));
        note.from = n.value("from", "");
        note.from_xuid = ParseXuid(n.value("from_xuid", json()));
        note.from_gamerpic = n.value("from_gamerpic", 0);
        note.text = n.value("text", "");
        note.time = n.value("time", int64_t(0));
        note.unread = n.value("unread", true);
        if (n.contains("data") && n["data"].is_object()) note.session_id = n["data"].value("session_id", "");
        if (note.id > newest_notification_ && !first_sync_) toasts.push_back(note);
        newest = std::max(newest, note.id);
        notifications.push_back(std::move(note));
      }
      std::vector<Message> messages;
      uint64_t newest_message = newest_message_;
      for (const json& m : list("messages")) {
        Message msg;
        msg.id = m.value("id", uint64_t(0));
        msg.with = m.value("with", "");
        msg.with_gamerpic = m.value("with_gamerpic", 0);
        msg.sent = m.value("sent", false);
        msg.text = m.value("text", "");
        msg.time = m.value("time", int64_t(0));
        msg.unread = m.value("unread", false);
        if (msg.id > newest_message_ && !msg.sent && !first_sync_)
          toasts.push_back({.kind = NotificationKind::kMessage, .from = msg.with,
                            .from_gamerpic = msg.with_gamerpic, .text = msg.text});
        newest_message = std::max(newest_message, msg.id);
        messages.push_back(std::move(msg));
      }
      auto gamerpics = server_gamerpics_;
      if (j.contains("gamerpics")) {
        gamerpics.clear();
        for (const json& g : list("gamerpics")) {
          const int n = g.value("gamerpic", 0);
          if (n >= kFirstServerGamerpic) gamerpics.push_back(n);
        }
      }
      const bool reconnect = !connected_ && !first_sync_;
      // A scoped client owns its five-minute menu limit. Keep the server's
      // normal heartbeat unless it explicitly offers a slower one.
      const auto seconds = [&](const char* key, int minimum, int maximum, int fallback) {
        const auto i = j.find(key);
        if (i == j.end() || !i->is_number_integer() || *i < minimum || *i > maximum) return fallback;
        return i->get<int>();
      };
      sync_interval_ = seconds("sync_interval_seconds", 3, 15, int(kSyncInterval));
      next_sync_ = now_ + sync_interval_;
      sync_tag_.clear();
      const char* lan = std::getenv("C2_LAN_CLOCK");
      const auto tag = j.find("sync_tag");
      if (lan && std::strcmp(lan, "1") == 0 && tag != j.end() && tag->is_string()) {
        const auto& value = tag->get_ref<const std::string&>();
        if (value.size() == 16 && value.find_first_not_of("0123456789abcdef") == std::string::npos)
          sync_tag_ = value;
      }
      const int idle = seconds("menu_idle_seconds", 60, 1800, 0);
      if (!scoped_ && (idle_seconds_ != idle || !connected_)) {
        idle_since_ = -1;
        warned_ = false;
      }
      idle_seconds_ = idle;
      me_ = std::move(me);
      if (me_.gamertag != remembered_.gamertag || me_.gamerpic != remembered_.gamerpic) {
        remembered_ = me_;
        SaveAccount();
      }
      public_ip_ = public_ip;
      xts_port_ = lan_picker() ? 0 : xts_port;
      relay_port_ = lan_picker() ? 0 : relay_port;
      relay_key_ = relay_key;
      friends_ = std::move(friends);
      requests_ = std::move(requests);
      notifications_ = std::move(notifications);
      newest_notification_ = newest;
      messages_ = std::move(messages);
      newest_message_ = newest_message;
      own_photo_ = own_photo;
      theme_quota_ = theme_quota;
      is_admin_ = is_admin;
      server_gamerpics_ = std::move(gamerpics);
      connected_ = true;
      first_sync_ = false;
      PublishSnapshot();
      if (themes_version != themes_version_ && !themes_in_flight_) ListThemes();
      if (titles_version != titles_version_ && !titles_in_flight_) ListTitles();
      if (on_notification) {
        if (reconnect) on_notification({.text = "Connected to RexLiveless."});
        for (const auto& note : toasts) on_notification(note);
      }
      return true;
    } catch (const json::exception&) {
      return false;
    } catch (const std::runtime_error&) {
      return false;
    }
  }

  void ListThemes() {
    if (now_ < retry_themes_) return;
    themes_listed_ = true;
    themes_in_flight_ = true;
    // Signed in, it says which this player likes.
    PostAccount("GET", "/api/themes", "", [this](const http::Response& r) {
      themes_in_flight_ = false;
      if (r.status != 200) {
        themes_listed_ = false;
        retry_themes_ = now_ + 60;
        return;
      }
      try {
        const json j = json::parse(r.body);
        std::vector<ServerTheme> themes;
        for (const json& t : j.value("themes", json::array())) themes.push_back(ParseTheme(t));
        themes_ = std::move(themes);
        themes_version_ = j.value("version", "");
      } catch (...) {
      }
    });
  }

  // Sends for the wanted game gamerpics, newest first, a couple at a time: a
  // long list scrolled past wants a picture per row for a moment, and only
  // the ones still on screen are worth the wait.
  void PumpGameGamerpics() {
    constexpr int kAtOnce = 2;
    constexpr double kForgetAfter = 0.5;  // seconds not asked for: off screen
    std::erase_if(game_gamerpic_wanted_, [this](const auto& w) { return now_ - w.second.asked > kForgetAfter; });
    while (game_gamerpics_in_flight_ < kAtOnce && !game_gamerpic_wanted_.empty()) {
      auto newest = std::max_element(game_gamerpic_wanted_.begin(), game_gamerpic_wanted_.end(),
                                     [](const auto& a, const auto& b) { return a.second.asked < b.second.asked; });
      const std::string name = newest->first;
      const WantedGamerpic want = newest->second;
      game_gamerpic_wanted_.erase(newest);
      game_gamerpic_requested_.insert(name);
      ++game_gamerpics_in_flight_;
      const auto path = game_gamerpic_dir_ / (name + ".png");
      static const http::Endpoint kCdn{"assets.xboxgamer.pics", 443, true};
      images_.Post(kCdn, "GET", "/titles/" + want.title_id + "/" + want.id + ".png", "", "",
                   [this, name, path](const http::Response& r) {
                     --game_gamerpics_in_flight_;
                     game_gamerpic_requested_.erase(name);
                     if (r.status != 200 || r.body.empty()) {
                       // Not there: never. Otherwise (no connection...) again in a while.
                       if (r.status == 404) game_gamerpic_missing_.insert(name);
                       else game_gamerpic_retry_at_[name] = now_ + 15.0;
                       return;
                     }
                     std::error_code ec;
                     std::filesystem::create_directories(game_gamerpic_dir_, ec);
                     std::ofstream(path, std::ios::binary | std::ios::trunc) << r.body;
                     game_gamerpic_png_[name] = r.body;
                   });
    }
  }

  void ListTitles() {
    if (now_ < retry_titles_) return;
    titles_listed_ = true;
    titles_in_flight_ = true;
    worker_.Post(endpoint_, "GET", "/api/titles", "", "", [this](const http::Response& r) {
      titles_in_flight_ = false;
      if (r.status != 200) {
        titles_listed_ = false;
        retry_titles_ = now_ + 60;
        return;
      }
      try {
        const json j = json::parse(r.body);
        std::map<std::string, TitleInfo> titles;
        for (const json& t : j.value("titles", json::array())) {
          TitleInfo info = ParseTitle(t);
          titles[info.title_id] = std::move(info);
        }
        titles_ = std::move(titles);
        titles_version_ = j.value("version", "");
      } catch (...) {
      }
    });
  }

  static TitleInfo ParseTitle(const json& t) {
    TitleInfo info;
    info.title_id = t.value("title_id", "");
    info.name = t.value("name", "");
    info.icon = t.value("icon", int64_t(0));
    for (const auto& [id, name] : t.value("boards", json::object()).items()) {
      if (name.is_string()) info.boards[uint32_t(std::strtoul(id.c_str(), nullptr, 10))] = name.get<std::string>();
    }
    for (const json& id : t.value("hidden_boards", json::array())) {
      if (id.is_number_unsigned()) info.hidden_boards.push_back(id.get<uint32_t>());
    }
    info.achievements_total = t.value("achievements_total", 0u);
    info.gamerscore_total = t.value("gamerscore_total", 0u);
    return info;
  }

  static ServerTheme ParseTheme(const json& t) {
    ServerTheme theme;
    theme.id = t.value("id", 0);
    theme.name = t.value("name", "");
    theme.author = t.value("author", "");
    theme.author_xuid = ParseXuid(t.value("author_xuid", json()));
    theme.data = t.value("data", json::object()).dump();
    theme.has_image = t.value("has_image", false);
    theme.nsfw = t.value("nsfw", false);
    theme.likes = t.value("likes", 0);
    theme.users = t.value("users", 0);
    theme.liked = t.value("liked", false);
    theme.created = t.value("created", int64_t(0));
    theme.updated = t.value("updated", int64_t(0));
    return theme;
  }

  // A theme the server sent back after a change, into the list; its id.
  int StoreTheme(const std::string& body) {
    try {
      const ServerTheme theme = ParseTheme(json::parse(body).at("theme"));
      auto it = std::find_if(themes_.begin(), themes_.end(), [&](const ServerTheme& t) { return t.id == theme.id; });
      if (it != themes_.end()) *it = theme;
      else themes_.insert(themes_.begin(), theme);
      return theme.id;
    } catch (...) {
      return 0;
    }
  }

  void ListGamerpics() {
    gamerpics_listed_ = true;
    worker_.Post(endpoint_, "GET", "/api/gamerpics", "", "", [this](const http::Response& r) {
      if (r.status != 200) return;
      try {
        ApplyGamerpicList(json::parse(r.body));
      } catch (...) {
      }
    });
  }

  void ApplyGamerpicList(const json& j) {
    if (!j.contains("gamerpics") || !j["gamerpics"].is_array()) return;
    server_gamerpics_.clear();
    for (const json& g : j["gamerpics"]) {
      const int n = g.value("gamerpic", 0);
      if (n >= kFirstServerGamerpic) server_gamerpics_.push_back(n);
    }
  }

  void PublishSnapshot() {
    std::lock_guard lock(snapshot_mutex_);
    snapshot_.signed_in = signed_in_;
    snapshot_.local_only = !service_enabled_;
    snapshot_.connected = connected_;
    snapshot_.me = me_;
    snapshot_.friends = friends_;
    snapshot_.public_ip = public_ip_;
    snapshot_.token = signed_in_ && service_enabled_ ? token_ : std::string{};
    snapshot_.server_host = endpoint_.host;
    snapshot_.server_port = endpoint_.port;
    snapshot_.server_tls = endpoint_.tls;
    snapshot_.xts_port = xts_port_;
    snapshot_.relay_port = relay_port_;
    snapshot_.relay_key = relay_key_;
  }

  void DirectCreateAccount(const std::string& gamertag, const std::string& password, int gamerpic,
                     Callback done) {
    InvalidateAccountRequests();
    authentication_pending_ = true;
    Post("POST", "/api/account/create", {{"gamertag", gamertag}, {"password", password}, {"gamerpic", gamerpic}},
         [this, done](const http::Response& r) { FinishLogin(r, done); });
  }

  void DirectSignIn(const std::string& gamertag, const std::string& password, Callback done) {
    InvalidateAccountRequests();
    authentication_pending_ = true;
    Post("POST", "/api/account/login", {{"gamertag", gamertag}, {"password", password}},
         [this, done](const http::Response& r) { FinishLogin(r, done); });
  }

  void DirectSignInRemembered(Callback done) {
    if (token_.empty()) return done({false, "No saved account."});
    InvalidateAccountRequests();
    authentication_pending_ = true;
    Post("POST", "/api/sync", SyncBody(), [this, done](const http::Response& r) {
      authentication_pending_ = false;
      if (r.status == 401) {
        // The remembered account (signed in from the start) is no longer valid.
        if (signed_in_) SignOut();
        else ForgetToken();
        return done({false, "Please sign in again."});
      }
      // Reachable or not, the remembered profile is signed in.
      InvalidateAccountRequests();
      ClearSession();
      me_ = remembered_;
      signed_in_ = true;
      next_sync_ = now_ + kSyncInterval;
      if (r.status == 200) ApplySync(r.body);
      PublishSnapshot();
      done({});
    });
  }

  void DirectSignOut() {
    InvalidateAccountRequests();
    if (!token_.empty()) Post("POST", "/api/account/logout", json::object(), nullptr);
    ForgetToken();
    ClearSession();
    PublishSnapshot();
  }

  void DirectSetGamerpic(int gamerpic) {
    me_.gamerpic = gamerpic;
    SaveAccount();
    Post("POST", "/api/profile", {{"gamerpic", gamerpic}}, nullptr);
    PublishSnapshot();
  }

  void LoadAccount() {
    if (ManagedAdapter()) return LoadAdapterAccount();
    std::ifstream file(account_path_);
    if (!file) {
      RG_INFO("RexLiveless: no saved account at {}", account_path_.string());
      return;
    }
    try {
      const json j = json::parse(file);
      Profile remembered;
      remembered.gamertag = j.value("gamertag", "");
      remembered.xuid = ParseXuid(j.value("xuid", json()));
      remembered.gamerpic = j.value("gamerpic", 0);
      if (!remembered.xuid || !ValidateGamertag(remembered.gamertag).empty())
        throw std::runtime_error("Invalid saved profile");
      // A token only means something to the server that issued it.
      if (j.value("server", "") == server_url_) token_ = j.value("token", "");
      remembered_ = std::move(remembered);
    } catch (...) {
      RG_WARN("RexLiveless: {} is not valid JSON", account_path_.string());
      return;
    }
    RG_INFO("RexLiveless: saved account {} at {} ({})", remembered_.gamertag, account_path_.string(),
            token_.empty() ? "signed out" : "signed in");
  }

  // Written whole to account.json.tmp, then moved over account.json, so a
  // failed or cut-short write never leaves half a file. A failure is logged:
  // without the file the player has to sign in again next time.
  void SaveAccount() {
    if (ManagedAdapter()) return;
    std::error_code ec;
    std::filesystem::create_directories(account_path_.parent_path(), ec);
    if (ec) {
      RG_WARN("RexLiveless: can't create {} to save the account: {}", account_path_.parent_path().string(),
              ec.message());
      return;
    }
    char xuid[17];
    std::snprintf(xuid, sizeof(xuid), "%016llX", static_cast<unsigned long long>(remembered_.xuid));
    const json j = {{"server", server_url_},
                    {"token", token_},
                    {"gamertag", remembered_.gamertag},
                    {"xuid", xuid},
                    {"gamerpic", remembered_.gamerpic}};
    std::filesystem::path temp = account_path_;
    temp += ".tmp";
    {
      std::ofstream file(temp, std::ios::trunc);
      if (!file) {
        RG_WARN("RexLiveless: can't write {}: {}", temp.string(), std::strerror(errno));
        return;
      }
      file << j.dump(2);
      file.close();
      if (!file) {
        RG_WARN("RexLiveless: couldn't finish writing {}", temp.string());
        std::filesystem::remove(temp, ec);
        return;
      }
    }
#ifdef _WIN32
    if (!MoveFileExW(temp.c_str(), account_path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
      ec = std::error_code(int(GetLastError()), std::system_category());
#else
    std::filesystem::rename(temp, account_path_, ec);
#endif
    if (ec) {
      RG_WARN("RexLiveless: can't save the account to {}: {}", account_path_.string(), ec.message());
      std::filesystem::remove(temp, ec);
      return;
    }
    RG_INFO("RexLiveless: saved the account to {}", account_path_.string());
  }

  void ForgetToken() {
    token_.clear();
    SaveAccount();
  }

  void LoadAdapterAccount() {
    if(endpoint_.host!="127.0.0.1") return;
    try {
      auto j=json::parse(saved_login::load(saved_login::file()));
      auto name=j.at("name").get<std::string>();
      if(ValidateGamertag(name).empty()) saved_name_=name;
    } catch(...) {}
  }

  // <data dir>/achievements.json: {"owner": xuid, "accounts": {xuid: first sign-in}}.
  // Returns the earliest unlock time that counts for this account (0 = all).
  int64_t AchievementsSince(uint64_t xuid) {
    if (!xuid) return INT64_MAX;
    if (xuid == since_xuid_) return since_;
    since_xuid_ = xuid;
    since_ = ReadAchievementsSince(xuid);
    return since_;
  }

  int64_t ReadAchievementsSince(uint64_t xuid) {
    char key[17];
    std::snprintf(key, sizeof(key), "%016llX", static_cast<unsigned long long>(xuid));
    const auto path = account_path_.parent_path() / "achievements.json";
    json j = json::object();
    if (std::ifstream file(path); file) {
      try {
        j = json::parse(file);
      } catch (...) {
        j = json::object();
      }
    }
    bool changed = false;
    if (!j.contains("owner") || !j["owner"].is_string()) {
      j["owner"] = key;
      changed = true;
    }
    if (!j.contains("accounts") || !j["accounts"].is_object()) j["accounts"] = json::object();
    if (!j["accounts"].contains(key)) {
      j["accounts"][key] = int64_t(std::time(nullptr));
      changed = true;
    }
    if (changed) std::ofstream(path, std::ios::trunc) << j.dump(2);
    if (j["owner"].get<std::string>() == key) return 0;
    return j["accounts"][key].get<int64_t>();
  }

  std::filesystem::path account_path_;
  std::filesystem::path lan_root_;
  std::filesystem::path gamerpic_dir_;
  std::filesystem::path theme_dir_;
  std::filesystem::path title_dir_;
  std::filesystem::path game_gamerpic_dir_;
  std::filesystem::path achievement_icon_dir_;
  std::string server_url_;
  http::Endpoint endpoint_;
  http::Worker worker_;
  http::Worker images_;  // game gamerpics from the archive's CDN, apart from the server's requests

  std::string saved_name_, token_;
  uint64_t account_generation_ = 0;
  bool authentication_pending_ = false;
  Profile remembered_;
  Profile me_;
  bool signed_in_ = false;
  bool scoped_ = false, service_enabled_ = true;
  bool restore_after_idle_ = false;
  bool connected_ = false;
  bool first_sync_ = true;
  bool sync_in_flight_ = false;
  bool achievements_in_flight_ = false;
  double now_ = 0.0;
// Owned by the Guide update thread. A host revision can trigger only one
// early sync. The normal sync still carries the proof if a request is lost.
struct RetirementPoll {
  double check_at = 0;
  uint64_t submitted = 0;

  bool Due(double now, bool healthy) {
    if (!healthy || now < check_at) return false;
    check_at = now + 0.20;
    return sessions::AbsentThrough() > submitted;
  }
  uint64_t Proof() {
    // Recheck using the game mutex just before sending. A new host may
    // have appeared since Due(). The adapter also checks revision ordering.
    auto n = sessions::AbsentThrough();
    if (n > submitted) submitted = n;
    return n;
  }
};

  RetirementPoll retirement_;
  double next_sync_ = 0;
  double retry_themes_ = 0, retry_titles_ = 0;
  int idle_seconds_ = 0;
  double idle_since_ = -1;
  bool warned_ = false;
  uint64_t newest_notification_ = 0;
  uint64_t newest_message_ = 0;
  int failed_syncs_ = 0;
  int sync_interval_ = int(kSyncInterval);
  std::string sync_tag_;
  std::vector<Message> messages_;
  std::vector<int> server_gamerpics_;
  int own_photo_ = 0;  // the account's uploaded photo, 0 if none
  bool gamerpics_listed_ = false;
  std::map<int, std::string> gamerpic_png_;
  std::set<int> gamerpic_requested_;
  std::map<int, double> gamerpic_retry_after_;
  std::vector<ServerTheme> themes_;
  std::string themes_version_;
  bool themes_listed_ = false;
  bool themes_in_flight_ = false;
  int theme_quota_ = 0;
  bool is_admin_ = false;
  std::map<std::string, std::string> achievement_icons_;  // "<title>_<id>_<version>" -> file
  std::set<std::string> achievement_icons_requested_;
  int theme_in_use_ = 0;
  std::map<std::string, std::string> theme_images_;
  std::set<std::string> theme_images_requested_;
  std::map<std::string, TitleInfo> titles_;
  std::string titles_version_;
  bool titles_listed_ = false;
  bool titles_in_flight_ = false;
  std::string title_reported_;  // this session's ReportTitleInfo went through
  bool title_report_in_flight_ = false;
  std::map<std::string, std::string> title_icons_;
  std::set<std::string> title_icons_requested_;
  std::vector<GamerpicGame> gamerpic_games_;
  bool gamerpic_games_ready_ = false;
  bool gamerpic_games_in_flight_ = false;
  double gamerpic_games_failed_at_ = -100.0;
  std::string gamerpic_games_error_;
  std::map<std::string, std::string> game_gamerpic_png_;
  std::set<std::string> game_gamerpic_requested_;
  std::set<std::string> game_gamerpic_missing_;          // the CDN said 404
  struct WantedGamerpic {
    std::string title_id, id;
    double asked = 0.0;  // now_ when last asked for
  };
  std::map<std::string, WantedGamerpic> game_gamerpic_wanted_;
  int game_gamerpics_in_flight_ = 0;
  std::map<std::string, double> game_gamerpic_retry_at_;  // after another failure
  std::string title_id_;
  std::string presence_;
  std::string public_ip_;
  uint16_t xts_port_ = 0;
  uint16_t relay_port_ = 0;
  std::string relay_key_;
  std::set<uint32_t> reported_;
  uint64_t since_xuid_ = 0;
  int64_t since_ = 0;

  std::vector<Friend> friends_;
  std::vector<FriendRequest> requests_;
  std::vector<Notification> notifications_;

  mutable std::mutex snapshot_mutex_;
  LiveSnapshot snapshot_;
};

}  // namespace

std::unique_ptr<Backend> CreateServerBackend(std::filesystem::path data_dir) {
  return std::make_unique<ServerBackend>(std::move(data_dir));
}

}  // namespace rexglue_guide
