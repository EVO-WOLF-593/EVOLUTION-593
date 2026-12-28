#pragma once

// optiscaler-renegado: installs ReShade from inside the menu, for DirectX games. Downloads the official setup from
// reshade.me (version with add-on support, which the ReShade panel needs), takes ReShade64.dll out of it, puts it
// next to the game and turns [Plugins] LoadReShade on. ReShade is loaded at the next start of the game.

#include <string>

namespace RenReShadeInstall
{
enum class State
{
    Idle,
    Working,
    Installed,
    Failed
};

enum class Error
{
    None,
    Download, // reshade.me couldn't be reached, and there is no setup file on disk
    BadFile,  // the setup file isn't what was expected
    Write     // the game folder can't be written
};

struct Status
{
    State state = State::Idle;
    Error error = Error::None;
    std::string version; // of the setup used
};

bool Present();  // ReShade64.dll is next to the game
void Start();    // on a background thread; nothing when already working
Status Get();
void Tick();     // once a frame from the menu: saves the setting after a successful install
void Enable();   // turns LoadReShade on and saves it
} // namespace RenReShadeInstall
