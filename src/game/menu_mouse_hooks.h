#pragma once
namespace condemned2::gfx { class Movie; }
namespace condemned2 {
void ObserveNetworkMenu(gfx::Movie& movie, bool title_screen);
void PublishNetworkMenu();
void RefreshPlayerMenuInput(gfx::Movie& movie);
void ProcessMenuMouse(gfx::Movie& movie);
bool CanActivateMainMenu(gfx::Movie& movie);
bool CanActivateMultiplayerMenu(gfx::Movie& movie);
}
