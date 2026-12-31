#pragma once

// EVOLUTION-593: ReShade from our menu. We register with it as one of its add-ons, through its public API
// (external/reshade/include), and keep a copy of what the menu shows. ReShade is only touched from its own callback, on the
// thread that presents: what the menu asks for waits there for the next frame

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace EvoReShade
{
enum class Status
{
    Absent,   // not loaded in this game
    NoAddons, // loaded, but a build that doesn't take add-ons
    Waiting,  // it hasn't drawn a frame yet
    Ready
};

struct Technique
{
    std::string file, name; // what it is asked for with
    std::string label, tooltip;
    bool on = false;
};

struct Setting
{
    enum class Kind
    {
        Bool,
        Int,
        Uint,
        Float
    };
    enum class Widget
    {
        Drag,
        Slider,
        Combo,
        Color
    };

    std::string name, label, tooltip, category;
    Kind kind = Kind::Float;
    Widget widget = Widget::Drag;
    uint32_t count = 1; // 1 to 4
    std::array<double, 4> value {};
    double low = 0, high = 0, step = 0; // low == high: no limits given
    std::vector<std::string> items;     // of a combo
};

struct Snapshot
{
    Status status = Status::Absent;
    bool on = false; // all the effects
    std::string preset;
    std::vector<Technique> techniques; // in the order they are drawn
    std::string watched;               // the effect file the settings are of
    std::vector<Setting> settings;
};

void Attach();   // looks for ReShade and registers; cheap when it is done already or there is none
void Shutdown(); // before our DLL goes away

Snapshot Get();                       // also tells that the menu is looking, so the copy is kept up to date
void Watch(const std::string& file);  // whose settings are wanted, empty for none

void SetOn(bool on);
void SetTechnique(const std::string& file, const std::string& name, bool on);
void SetSetting(const std::string& file, const Setting& setting); // its value
void ResetSettings(const std::string& file);
void SetPreset(const std::string& path); // UTF-8
void Reload(const std::string& file = {}); // empty: all, also looks for new files
} // namespace EvoReShade
