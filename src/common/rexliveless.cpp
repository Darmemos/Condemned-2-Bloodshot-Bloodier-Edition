#include <cstdlib>
#include "rexliveless.h"
#include "input.h"
#include "settings_menu.h"
#include "ui_text.h"
#include "guide_input_release.h"
#include "app/app.h"
#include "app/host_events.h"
#include "app/host_window.h"
#include "core/input.h"
#include "core/log.h"
#include <chrono>
#include <cinttypes>
#include "gpu/backend.h"
#include <atomic>
#include <rex/ui/ui_system.h>
#include <rexglue_guide/guide.h>
#include "../../third_party/rexliveless/src/guest.h"
#include "../../third_party/rexliveless/src/live.h"
#include "../../third_party/rexliveless/src/input.h"
#include "../../third_party/rexliveless/src/net.h"

namespace condemned2 {
namespace {
rex::ui::IUISystem ui;
std::atomic<bool> input_held{false};
bool installed = false;

// Sample outside the packet path. A long frame or a minimized window can
// delay a report, so the actual interval is part of every record.
using Clock = std::chrono::steady_clock;
bool trace_network = false, previous_active = false;
Clock::time_point last_sample{};
void ReportTraffic(bool focused, bool final = false) {
    if (!trace_network) return;
    const auto now = Clock::now();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - last_sample).count();
    if (!final && elapsed < 1000) return;
    last_sample = now;
    const bool active = app::kGame.network_session_active && app::kGame.network_session_active();
    const auto t = rexglue_guide::net::TakeTrafficSample(!active || final);
    const bool report = active || previous_active || t.tx || t.rx || t.joins || t.leaves ||
                        t.tx_fail || t.rx_fail || t.resets || t.truncated || t.duplicates;
    previous_active = active;
    if (!report) return;
    LOGR("match-net interval_ms=%lld active=%d focused=%d tx=%" PRIu64 " rx=%" PRIu64
         " tx_bytes=%" PRIu64 " rx_bytes=%" PRIu64 " relay_tx=%" PRIu64 " relay_rx=%" PRIu64
         " gap_ms=%" PRId64 " since_rx_ms=%" PRId64 " duplicates=%" PRIu64 " truncated=%" PRIu64
         " tx_fail=%" PRIu64 " rx_fail=%" PRIu64 " resets=%" PRIu64 " joins=%" PRIu64
         " join_fail=%" PRIu64 " leaves=%" PRIu64 " leave_fail=%" PRIu64
         " compact_tx=%" PRIu64 " compact_rx=%" PRIu64 " saved_tx_bytes=%" PRIu64 " saved_rx_bytes=%" PRIu64,
         (long long)elapsed, int(active), int(focused), t.tx, t.rx, t.tx_bytes, t.rx_bytes,
         t.relay_tx, t.relay_rx, t.max_rx_gap_ms, t.since_rx_ms, t.duplicates, t.truncated,
         t.tx_fail, t.rx_fail, t.resets, t.joins, t.join_fail, t.leaves, t.leave_fail,
         t.compact_tx, t.compact_rx, t.saved_tx_bytes, t.saved_rx_bytes);
}

void Observe(int port, const input::Pad& pad) {
    rexglue_guide::ObservePad(port, pad.buttons, pad.left_trigger, pad.right_trigger,
                            pad.lx, pad.ly, int(ControllerPromptFamily(pad.family)));
}
}

void RexLivelessWindow(void* window) {
    SettingsWindow(window);
    rexglue_guide::ConfigureFonts(ImGui::GetIO().Fonts);
    // Adding Guide fonts invalidates the atlas; install color sprites last.
    FinalizeSettingsFonts();
}

void InitializeRexLiveless(const std::filesystem::path& data_dir) {
    std::lock_guard lock(app::UiLock());
    if (installed) return;
    rexglue_guide::Config config;
    if (const char* binding=std::getenv("BLOODSHOT_GUIDE_KEY"); binding && *binding)
        config.bind=binding;
    config.translate=[](std::string_view text){return UiDisplayText(text);};
    config.title_name = "Condemned 2: Bloodshot";
    config.data_dir = data_dir / "rexliveless";
    config.sign_in_at_startup = [] { return false; }; // Restore the local identity without an HTTP login.
    config.create_texture = [](uint32_t width, uint32_t height, const uint8_t* rgba) {
        return ImTextureID(gpu::CreateUiTexture(width, height, rgba));
    };
    config.destroy_texture = [](ImTextureID texture) { gpu::DestroyUiTexture(uint64_t(texture)); };
    rexglue_guide::Install(ui, std::move(config));
    rexglue_guide::guest::InstallExports();
    trace_network = diag::Requested("C2_MATCH_NETWORK");
    previous_active = false;
    last_sample = Clock::now();
    rexglue_guide::net::SetTrafficTracing(trace_network);
    installed = true;
}

bool RexLivelessMessage(void* window, uint32_t message, uintptr_t key, intptr_t flags, intptr_t* result) {
    // ImGui already received F10; consume system-key forms too so Windows cannot arm its menu.
    if (key == VK_F10 && (message == WM_KEYDOWN || message == WM_KEYUP ||
                         message == WM_SYSKEYDOWN || message == WM_SYSKEYUP)) {
        SettingsMessage(window, message, key, flags, result);
        if (result) *result = 0;
        return true;
    }
    return SettingsMessage(window, message, key, flags, result);
}

void DrawRexLiveless(double fps) {
    DrawSettingsMenu(fps);
    if (!installed) return;
#ifdef _WIN32
    ReleaseStaleGuideAltKeys((GetAsyncKeyState(VK_LMENU) & 0x8000) != 0,
                            (GetAsyncKeyState(VK_RMENU) & 0x8000) != 0);
#endif
    const auto window = static_cast<app::HostWindow>(app::Window());
    const bool focused = window && app::FocusedWindow() == window && !app::Minimized(window);
    ReportTraffic(focused);
    for (int port = 0; port < app::kPorts; ++port)
        Observe(port, focused ? input::PollController(port) : input::Pad{});
    ui.Draw();
    const bool held = rexglue_guide::IsOpen();
    if (input_held.exchange(held) != held) {
        SetGuideInputOpen(held);
        SetPcSettingsSuspended(held);
    }
}

void RexLivelessPad(int port, input::Pad& pad) {
    std::lock_guard lock(app::UiLock());
    Observe(port, pad);
    KeyboardPad(port, pad);
}

bool RexLivelessInputHeld() { return input_held.load(); }
void RequestRevivalSignIn() { rexglue_guide::live::RequestSignIn(); }
bool RevivalSignedIn() { return rexglue_guide::live::Snapshot().signed_in; }
bool RexLivelessOnline() { return rexglue_guide::live::Online(); }

void ShutdownRexLiveless() {
    {
        std::lock_guard lock(app::UiLock());
        if (!installed) return;
        ReportTraffic(false, true);
        rexglue_guide::net::SetTrafficTracing(false);
        rexglue_guide::Shutdown();
        input_held = false;
        SetGuideInputOpen(false);
        installed = false;
    }
    rexglue_guide::guest::Shutdown();
}
}
