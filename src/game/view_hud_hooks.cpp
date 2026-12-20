#include "view_hud_hooks.h"
#include "../../third_party/rexliveless/src/lan_clock.h"
#include <cstdio>
#include "common/view_settings.h"
#include "app/app.h"
#include <algorithm>

namespace condemned2 {
namespace {
using gfx::Movie;
using gfx::Value;
constexpr const char* hud = "_root.player.c_PlayerHUD";
const std::string reticle = std::string(hud) + ".hud_crosshair";

bool ObjectExists(Movie& movie, const std::string& path) {
    Value value;
    return movie.Get(path,value) && value.type == 4;
}
bool VisibleClip(Movie& movie, const std::string& path) {
    // Resolve the clip itself before traversing a property: this TU's GFx
    // property resolver can dereference a missing intermediate MovieClip.
    return ObjectExists(movie,path) && movie.Visible(path);
}

void RepairEmptyFirearmHud(Movie& movie) {
    Value weapon;
    const std::string owner = hud;
    if (!movie.Get(owner+".currentlyEquippedFirearm",weapon) || weapon.type!=4) return;
    // Authored WeaponAcquire searches for lowercase "_melee" in mixed-case
    // record names; AmmoCountChanged also leaves the previous gun's count.
    struct Entry { const char* record; const char* icon; const char* ammo; };
    static constexpr Entry entries[] = {
        {"Handgun_22_Melee","HandGun_22","22ammo"},
        {"Handgun_38_Melee","HandGun_38","38ammo"},
        {"Handgun_44_Melee","HandGun_44","44ammo"},
        {"Handgun_9mm_Melee","HandGun_9mm","subgunammo"},
        {"Shotgun_Double_Melee","Shotgun_Double","shotgunammo"},
        {"Shotgun_Pump_Melee","Shotgun_Pump","shotgunammo"},
        {"Shotgun_Riot_Melee","Shotgun_Riot","shotgunammo"},
        {"Rifle_Assault_Melee","Rifle_Assault","rifleammo"},
        {"Rifle_Lever_Melee","Rifle_Lever","rifleammo"},
        {"Subgun_Street_Melee","SubGun_Street","subgunammo"},
        {"SubGun_Street_Melee","SubGun_Street","subgunammo"},
    };
    const Entry* entry=nullptr;
    for (const auto& candidate:entries) if(weapon.text==candidate.record) {entry=&candidate;break;}
    const std::string stamp=owner+"._c2EmptyFirearmHud";
    Value previous;
    const bool stamped=movie.Get(stamp,previous)&&previous.type==4&&!previous.text.empty();
    if (!entry) {if(stamped)movie.Set(stamp,Value::String(""));return;}
    double count=0;
    if(stamped&&previous.text==weapon.text&&movie.Number(owner+".n_AmmoCount",count)&&count==0)return;
    const std::string ammo=owner+".ammo";
    if(!ObjectExists(movie,ammo)||!ObjectExists(movie,ammo+".weaponSelector")||
       !ObjectExists(movie,ammo+".ammoSelector")||!ObjectExists(movie,ammo+".ammoCount"))return;
    if(!movie.Invoke(ammo+".weaponSelector.gotoAndStop",{Value::String(entry->icon)})||
       !movie.Invoke(ammo+".ammoSelector.gotoAndStop",{Value::String(entry->ammo)})||
       !ObjectExists(movie,ammo+".ammoSelector.ammocounter")||
       !movie.Set(owner+".n_AmmoCount",Value::Number(0))||
       !movie.Invoke(owner+".UpdateAmmoDisplay",{}))return;
    movie.Set(stamp,weapon);
}

bool Readable(uint32_t address, uint32_t bytes) {
    return address && bytes && address <= UINT32_MAX-bytes &&
        mem::IsCommitted(address) && mem::IsCommitted(address+bytes-1);
}

// TU 0x201. Observe the clocks used by the game without changing the timer,
// the simulation, or the HUD. Only enable in a diagnostic multiplayer run.
int64_t ClockMilliseconds(uint32_t manager_slot, uint32_t timer_offset) {
    if (!Readable(manager_slot,4)) return -1;
    const auto manager = kernel::R32(manager_slot);
    if (!Readable(manager,timer_offset+4)) return -1;
    const auto timer = kernel::R32(manager+timer_offset);
    return Readable(timer,52) ? int64_t(kernel::R32(timer+48)) : -1;
}

void TraceMatchClock(Movie& movie) {
    static const bool enabled = diag::Requested("C2_MATCH_CLOCK");
    if (!enabled || !app::kGame.network_session_active || !app::kGame.network_session_active()) return;
    static thread_local int64_t next_ms = 0;
    const int64_t now = kernel::GuestNs() / 1000000;
    if (now < next_ms) return;
    next_ms = now + 500;
    // sub_82183A98 (client), sub_821C5708 (host), sub_8240EE30 (HUD).
    const auto client = ClockMilliseconds(0x829277B0,2420);
    const auto server = ClockMilliseconds(0x8292BB70,1044);
    double end = 0;
    const bool has_end = movie.Number("_global.g_nMonolithPlayerGameTimer",end);
    Value display;
    const std::string path = std::string(hud)+".game_time_txt";
    const bool has_text = ObjectExists(movie,path) && movie.Get(path+".text",display) &&
        display.type == 4 && !display.text.empty() && display.text.size() <= 10 &&
        display.text.find_first_not_of("0123456789:") == std::string::npos;
    LOGR("match-clock guest_ms=%lld client_ms=%lld server_ms=%lld end_s=%.3f hud=%s",
         (long long)now,(long long)client,(long long)server,has_end ? end : -1.0,
         has_text ? display.text.c_str() : "-");
}
uint32_t Method(uint32_t object, uint32_t table_offset, uint32_t slot) {
    if (!Readable(object,table_offset+4)) return 0;
    const uint32_t table = kernel::R32(object+table_offset);
    return Readable(table,slot+4) ? kernel::R32(table+slot) : 0;
}

// The original GetVariable822305E8 uses this resolver/string ownership; keep
// its internal MovieClip value until retaining the exact named character.
uint32_t RetainReticle(const PPCContext& context, Movie& movie) {
    const uint32_t view = kernel::R32(movie.Object()+4);
    if (!Readable(view,40)) return 0;
    const uint32_t root = kernel::R32(view+36), get_environment = Method(root,0,64);
    if (!get_environment) return 0;
    const uint32_t environment = uint32_t(movie.Native(get_environment,{root}));
    if (!Readable(environment,136)) return 0;
    const uint32_t strings = kernel::R32(environment+132);
    if (!Readable(strings,536)) return 0;
    const uint32_t scratch = ((uint32_t(context.r[1])-0x4000)&~15u)+0x2000;
    const uint32_t name = scratch, handle = scratch+0x100, value = scratch+0x110;
    if (!Readable(scratch,0x120)) return 0;
    std::memcpy(kernel::HostPtr(name),reticle.c_str(),reticle.size()+1);
    const uint32_t node = uint32_t(movie.Native(0x822775E8,{strings+532,name}));
    if (!Readable(node,16) || kernel::R32(node) == UINT32_MAX) return 0;
    kernel::W32(node,kernel::R32(node)+1);
    kernel::W32(handle,node);
    std::memset(kernel::HostPtr(value),0,16);
    uint32_t result = 0;
    if (movie.Native(0x8225E9B0,{environment,handle,value,0,0,0,0}) && kernel::R8(value) == 6) {
        const uint32_t candidate = uint32_t(movie.Native(0x8227B4F0,{value,environment}));
        const uint32_t retain = Method(candidate,8,0);
        if (Readable(candidate,76) && retain && Method(candidate,8,4) && Method(candidate,0,20)) {
            movie.Native(retain,{candidate});
            result = candidate;
        }
    }
    if (kernel::R8(value) >= 4) movie.Native(0x8227BF48,{value});
    const uint32_t count = kernel::R32(node)-1;
    kernel::W32(node,count);
    if (!count) movie.Native(0x82277360,{node});
    return result;
}
}

bool ViewHudDraw::Set(const std::string& path, const gfx::Value& value) {
    Value before;
    if (!movie.Get(path,before) || before.type != value.type || !movie.Set(path,value)) return false;
    restore.emplace_back(path,std::move(before));
    return true;
}

bool ViewHudDraw::Tint(const PPCContext& context, uint32_t rgb) {
    character = RetainReticle(context,movie);
    if (!character) return false;
    invalidate = Method(character,0,20);
    release = Method(character,8,4);
    for (size_t i = 0; i < color.size(); ++i) color[i] = kernel::R32(character+44+uint32_t(i)*4);
    // Exact Color.setRGB822B3F50 changes RGB multiplier/add pairs at+44;
    // its alpha multiplier/add pair is preserved, including native fades.
    for (uint32_t i = 0; i < 3; ++i) {
        kernel::W32(character+44+i*8,0);
        const float channel = float((rgb >> (16-i*8))&255);
        kernel::W32(character+48+i*8,std::bit_cast<uint32_t>(channel));
    }
    movie.Native(invalidate,{character,0});
    return true;
}

void ViewHudDraw::SyncMatchDisplay() {
    namespace clock = rexglue_guide::lan_clock;
    if (!clock::Enabled() || !app::kGame.network_session_active || !app::kGame.network_session_active()) return;
    static const std::string path = std::string(hud) + ".game_time_txt";
    static const std::string text = path + ".text";
    Value field;
    double end = 0;
    if (!ObjectExists(movie,path) || !movie.Get(text,field) || field.type != 4 ||
        !movie.Number("_global.g_nMonolithPlayerGameTimer",end) || !(end > 0 && end < clock::None)) return;
    const auto raw = clock::Parse(field.text);
    if (raw == clock::None) return;
    const auto now = std::chrono::steady_clock::now();
    const auto sample = clock::display.Observe(raw, uint16_t(end), now);
    uint16_t shown = raw;
    if (sample.target != raw) {
        char value[12];
        std::snprintf(value,sizeof(value),"%u:%02u",unsigned(sample.target/60),unsigned(sample.target%60));
        // The draw guard restores the original field immediately after rendering.
        if (Set(text,Value::String(value))) {
            shown = sample.target;
            clock::display.Painted(raw, shown, now);
        }
    }
    static const bool trace = diag::Requested("C2_MATCH_CLOCK");
    static thread_local clock::Stamp next{};
    if (trace && now >= next) {
        next = now + std::chrono::milliseconds(500);
        const auto seconds = [](uint16_t s) { return s == clock::None ? -1 : int(s); };
        LOGR("match-display host=%d phase=%d raw=%d shown=%d remote=%d remote_shown=%d peers=%u age_ms=%d",
             int(sample.host),int(end),int(raw),int(shown),seconds(sample.remote),
             sample.host ? seconds(sample.reported) : -1,sample.peers,sample.age_ms);
    }
}

ViewHudDraw::ViewHudDraw(const PPCContext& context, gfx::Movie& target) : movie(target) {
    const auto preferences = GetViewPreferences();
    if (!movie) return;
    if (!Readable(0x82936328,4) || kernel::R32(0x82936328) != 2 ||
        !Readable(0x829363E4,1) || kernel::R8(0x829363E4) ||
        // Root AS0x7C1 creates player_all with NewObject; only its attached HUD
        // is a MovieClip. The plain player owner has no _visible property.
        !ObjectExists(movie,"_root.player") || !VisibleClip(movie,hud)) return;
    TraceMatchClock(movie);
    SyncMatchDisplay();
    RepairEmptyFirearmHud(movie);
    if (preferences.show_hud && preferences.reticle_percent == 100 &&
        preferences.reticle_color == kOriginalReticleColor) return;
    const bool native_reticle = VisibleClip(movie,reticle);
    bool scaled = false, tinted = false;
    if (!preferences.show_hud) {
        // Authored status displays only. Keep objective_m's timed hints,
        // pickup/action/trigger prompts, sync subtitles and separate menus.
        constexpr const char* status[] = {
            "SP_PlayerHealthbar","MP_Healthbar","ammo","taser","comboFade","chainIcon",
            "bloodComboCountdown","holsterIcon","specNotify","alcIcon","breakicon",
            "teammate0Health_m","teammate1Health_m","score_screen_m","mpCrimeSceneBar0","mpCrimeSceneBar1",
            "round_winner_txt","game_result_txt","game_result_cond_txt","sprintmeter","timerBg",
            "game_time_txt","respawn_time_txt0","dmgAnim","comboText","AIDebugInfo_txt","AIText_m",
            "build_version","fps_txt","playerPosX_txt","playerPosY_txt","playerPosZ_txt","hud_crosshair"
        };
        for (const char* clip : status) {
            const std::string path = std::string(hud)+'.'+clip;
            if (VisibleClip(movie,path)) Set(path+"._visible",Value::Bool(false));
        }
    } else if (native_reticle) {
        const double scale = std::min(preferences.reticle_percent,200u)/100.;
        if (scale == 0) scaled = Set(reticle+"._visible",Value::Bool(false));
        else {
            if (scale != 1) {
                double x,y,sx,sy,rotation;
                if (movie.Number(reticle+"._x",x) && movie.Number(reticle+"._y",y) &&
                    movie.Number(reticle+"._xscale",sx) && movie.Number(reticle+"._yscale",sy) &&
                    movie.Number(reticle+"._rotation",rotation)) {
                    // Sprite575 is authored at(615.05,309) in the1280x720 HUD.
                    // Keep its aim point(24.95,51) fixed while resizing.
                    const double angle = rotation*3.14159265358979323846/180;
                    const double ax = 24.95*sx/100, ay = 51*sy/100;
                    const double dx = std::cos(angle)*ax-std::sin(angle)*ay;
                    const double dy = std::sin(angle)*ax+std::cos(angle)*ay;
                    const size_t start = restore.size();
                    scaled = Set(reticle+"._x",Value::Number(x+(1-scale)*dx)) &&
                        Set(reticle+"._y",Value::Number(y+(1-scale)*dy)) &&
                        Set(reticle+"._xscale",Value::Number(sx*scale)) &&
                        Set(reticle+"._yscale",Value::Number(sy*scale));
                    if (!scaled) while (restore.size() > start) {
                        movie.Set(restore.back().first,restore.back().second); restore.pop_back();
                    }
                }
            }
            if (preferences.reticle_color <= 0xFFFFFF) tinted = Tint(context,preferences.reticle_color);
        }
    }
    static thread_local ViewPreferences observed;
    static thread_local bool reported = false, last_visible = false, last_tinted = false;
    static thread_local unsigned reports = 0;
    if (reports < 48 && (!reported || native_reticle != last_visible || tinted != last_tinted ||
        preferences.show_hud != observed.show_hud || preferences.reticle_percent != observed.reticle_percent ||
        preferences.reticle_color != observed.reticle_color)) {
        ++reports; reported = true; observed = preferences; last_visible = native_reticle; last_tinted = tinted;
        LOGR("native HUD: status=%u reticle_percent=%u color=%07X native_reticle=%u scaled=%u tinted=%u character=%08X",
             preferences.show_hud,preferences.reticle_percent,preferences.reticle_color,native_reticle,scaled,tinted,character);
    }
}

ViewHudDraw::~ViewHudDraw() {
    if (character) {
        for (size_t i = 0; i < color.size(); ++i) kernel::W32(character+44+uint32_t(i)*4,color[i]);
        movie.Native(invalidate,{character,0});
        movie.Native(release,{character,0});
    }
    for (auto it = restore.rbegin(); it != restore.rend(); ++it) movie.Set(it->first,it->second);
}
}
