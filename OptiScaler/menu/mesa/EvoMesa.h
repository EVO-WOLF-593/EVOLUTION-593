#pragma once

// EVOLUTION-593: our menu, the control desk. A picture with the pieces (mesa.png) and hand written titles, put together with
// ImGui, so it is the same one in DirectX 11, DirectX 12 and Vulkan

#include <imgui/imgui.h>

class IFeature;

namespace EvoMesa
{
struct Frame
{
    IFeature* feature = nullptr; // the upscaler, if there is one
    double shown = 0.0;          // frames per second on the screen
    double real = 0.0;           // the game's own, 0 when they aren't told apart
    bool dlss = false;           // this card can run it
    bool intel = false;
    ImVec4 (*tone)(const ImVec4&) = nullptr; // colours for an HDR screen
    void (*keys)() = nullptr;                // draws the controls to change the keys
};

const char* L(const char* spanish, const char* english); // in the language chosen

void Prepare(); // before ImGui's frame starts: letters and picture
void Render(const Frame& frame);
void Counter(const Frame& frame); // the frames per second over the game, with the menu closed too
void Closed();                    // the menu went away: what was changed is saved

void Splash(const char* key, float alpha, ImVec4 (*tone)(const ImVec4&)); // when the game starts

bool ClassicOpen(); // OptiScaler's own menu, for its advanced settings
void CloseClassic();

// For what goes in the drawers
void Heading(const char* text);
bool Check(const char* label, bool* on);
void Tip(const char* text);
} // namespace EvoMesa
