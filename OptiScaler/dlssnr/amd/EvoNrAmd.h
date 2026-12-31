#pragma once
#include <string>
#include <vector>

// EVOLUTION-593: Neural Rendering on Radeon. All the work is DLSSNR-AMD's (mochizuki0323, MIT), an ordinary OptiScaler
// plugin that our installer puts where its author does: OptiScaler\plugins\dlssnr-amd.asi, dlssnr-amd\ and dlssnr-amd.ini.
// The plugin reads that file again whenever it is saved: here our menu's settings are written to it, nothing else.
namespace EvoNrAmd
{
void BeforeLoad(); // the plugin is about to be loaded: its file says already what our settings say
bool Here();       // it is loaded in this game
void Sync();       // every frame: writes the settings that changed

struct Network
{
    const char *name, *spanish, *english;
};
const std::vector<Network>& Networks(); // those whose data is installed
std::string Chosen();
void Choose(const char* name);
bool Fresh(); // turned on a moment ago: the first time in a game it needs about a minute to get ready
} // namespace EvoNrAmd
