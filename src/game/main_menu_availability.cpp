#include "main_menu_availability.h"
#include <chrono>
#include "menu_mouse_hooks.h"
#include "native_gfx.h"
#include "common/rexliveless.h"

namespace condemned2 {
namespace {
using gfx::Movie;
using gfx::Value;
constexpr const char* owner="_root.g_MainMenu";
const std::string filters="_root.c_Prompts.m_RootObject.left_prompt_left";
constexpr const char* multi_owner="_root.g_MultiMenu";

// Game thread only. Never retain a Movie across frames.
using Clock = std::chrono::steady_clock;
enum class Entry { Idle, Requested, Guide, Connecting, Instant };
Entry entry = Entry::Idle;
Clock::time_point deadline;
bool LiveFocused(Movie& movie) {
    double focus;
    return movie.Number(std::string(multi_owner)+".m_nFocusIndex",focus) && focus==0;
}

void AvailabilityNumber(Movie& movie,const std::string& path,const std::string& saved,bool online,double unavailable) {
    double original;
    if(online){
        if(movie.Number(saved,original)&&movie.Set(path,Value::Number(original)))movie.Set(saved,Value{1});
    }else{
        if(!movie.Number(saved,original)){
            if(!movie.Number(path,original)||!movie.Set(saved,Value::Number(original)))return;
        }
        movie.Set(path,Value::Number(unavailable));
    }
}

bool MainFocus(Movie& movie,int index,const char* expected) {
    double focus;
    std::string name;
    return movie.Number(std::string(owner)+".m_nFocusIndex",focus)&&focus==index&&
        movie.Text(std::string(owner)+".m_FrameLabels."+std::to_string(index),name)&&name==expected;
}

bool MultiplayerLabels(Movie& movie) {
    std::string online,lan;
    return movie.Text(std::string(multi_owner)+".m_FrameLabels.0",online)&&online=="xboxlive"&&
        movie.Text(std::string(multi_owner)+".m_FrameLabels.1",lan)&&lan=="systemlink";
}


}

bool InstantActionPending() { return entry == Entry::Instant && Clock::now() <= deadline; }

MainMenuAvailabilityDraw::MainMenuAvailabilityDraw(gfx::Movie& target):movie(target) {
    if(RevivalSignedIn()||!CanActivateMainMenu(movie)||!MainFocus(movie,2,"instantaction")||
       !movie.LiveClip(filters)||!movie.Visible(filters))return;
    std::string text;
    constexpr const char* token="#ScreenMulti_FiltersTab";
    if(!movie.Text(filters+".txt.text",text)||(text!=token&&text!=movie.Localize(token)))return;
    // CMainMenu.UpdatePrompts authors Filters in LEFT_LEFT only for Instant
    // Action. Hide its entire caption/glyph clip for this draw in either input
    // mode, then restore the native state before menu actions can change focus.
    restore_filters=movie.Set(filters+"._visible",Value::Bool(false));
}

MainMenuAvailabilityDraw::~MainMenuAvailabilityDraw() {
    if(restore_filters&&movie.LiveClip(filters))movie.Set(filters+"._visible",Value::Bool(true));
}

void UpdateMainMenuAvailability(gfx::Movie& movie) {
    const bool online=RexLivelessOnline();
    if(CanActivateMultiplayerMenu(movie)&&MultiplayerLabels(movie)){
        if(entry!=Entry::Idle) {
            if(!LiveFocused(movie)) entry=Entry::Idle;
            else if(RexLivelessInputHeld()) entry=Entry::Guide;
            else if(online) {
                entry=Entry::Idle;
                movie.Invoke(std::string(multi_owner)+".HandleKeyDown",{Value::Number(13)});
                return;
            } else if(entry==Entry::Guide) {
                entry=RevivalSignedIn() ? Entry::Connecting : Entry::Idle;
                deadline=Clock::now()+std::chrono::seconds(8);
            } else if(Clock::now()>deadline) entry=Entry::Idle;
        }
    }
    if(!CanActivateMainMenu(movie))return;
    if(InstantActionPending() && MainFocus(movie,2,"instantaction")) {
        if(!online) return;
        entry=Entry::Idle;
        movie.Invoke(std::string(owner)+".HandleKeyDown",{Value::Number(13)});
        return;
    }
    entry=Entry::Idle;
    std::string instant;
    if(movie.Text(std::string(owner)+".m_FrameLabels.2",instant)&&instant=="instantaction"){
        const std::string row=std::string(owner)+".m_mcMenu.Main_InstantAction_MC";
        if(movie.LiveClip(row)){
            AvailabilityNumber(movie,row+"._alpha",row+"._c2LiveAlpha",RevivalSignedIn(),30);
            AvailabilityNumber(movie,row+".baseText_MC.label_Txt.textColor",row+"._c2LiveColor",RevivalSignedIn(),0x888888);
        }
    }

}

bool HandleUnavailableMainMenuKey(gfx::Movie& movie,uint32_t key) {
    if(key==27 || key==38 || key==40) entry=Entry::Idle;
    if(RexLivelessOnline()||(key!=13&&key!=16))return false;
    if(CanActivateMainMenu(movie)){
        if(MainFocus(movie,2,"instantaction")){
            if (!RevivalSignedIn()) return true;
            if (key==16) return false;
            entry=Entry::Instant;
            deadline=Clock::now()+std::chrono::seconds(8);
            return true;
        }
        if(key==13&&MainFocus(movie,1,"multiplayer")){
            // Use the native entry so the MP database, stack and Back cleanup
            // remain intact; only its Xbox Live sign-in prerequisite is skipped.
            movie.Invoke("_root.objAudioManager.playInputSelectSnd",{});
            if(movie.Invoke("_root.objAudioManager.stopMainMenuBGAudio",{}))
                if(!movie.Invoke("_root.StartMultiplayerMenu",{Value::Bool(true)})&&CanActivateMainMenu(movie))
                    movie.Invoke("_root.objAudioManager.startMainMenuBGAudio",{});
            return true;
        }
        return false;
    }
    if(key!=13 || !CanActivateMultiplayerMenu(movie) || !MultiplayerLabels(movie) || !LiveFocused(movie))
        return false;
    entry=RevivalSignedIn() ? Entry::Connecting : Entry::Requested;
    deadline=Clock::now()+std::chrono::seconds(8);
    if (entry==Entry::Requested) RequestRevivalSignIn();
    return true;
}
}
