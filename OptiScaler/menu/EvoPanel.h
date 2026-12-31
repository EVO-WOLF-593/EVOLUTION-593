#pragma once

#include <misc/EvoReShade.h>

#include <string>

// EVOLUTION-593: what the drawers of our menu (mesa/EvoMesa) hold
namespace EvoPanel
{
void ToggleSmoother(); // its key was pressed

void RenderNeuralRendering();
bool ToggleNeuralRendering(); // its key was pressed; false when there is none in this game

struct ReShadeView
{
    EvoReShade::Snapshot rs;
    bool ready = false;
    std::string message;          // why it isn't
    const char* button = nullptr; // what can be done about it
};
ReShadeView LookAtReShade(); // every frame that the menu is open
void PressReShadeButton();
void NextPreset(int step);
std::string PresetName();

void RenderReShadePresets(const EvoReShade::Snapshot& rs);
void RenderReShadeEffect(const EvoReShade::Snapshot& rs, const std::string& file);
void RenderReShadeCatalogue();
void RenderReShadeUninstall(); // nothing when there is no ReShade
} // namespace EvoPanel
