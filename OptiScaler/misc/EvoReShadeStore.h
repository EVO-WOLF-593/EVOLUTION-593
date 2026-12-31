#pragma once

// EVOLUTION-593: ReShade's effects, one by one, from the official list its own setup uses (the "list" branch of
// crosire/reshade-shaders). Nothing is read from the internet until it is asked for. Written from the format of that list

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace EvoReShadeStore
{
struct Package
{
    std::string name, description;
    std::string url;                       // the zip
    std::string page;                      // where its authors show it
    std::filesystem::path shaders, textures; // inside the game's folder, relative
    std::vector<std::string> effects;      // .fx files, as the list writes them
    bool required = false;                 // has the headers the others include
};

enum class List
{
    None,
    Loading,
    Ready,
    Failed
};

enum class State
{
    Absent,
    Installing,
    Installed,
    Failed
};

enum class Error
{
    None,
    Network, // it couldn't be downloaded
    BadFile, // the zip isn't what was expected, or doesn't have the effect
    Write    // the game's folder can't be written
};

struct Snapshot
{
    List list = List::None;
    bool busy = false; // reading the list or installing
    std::vector<Package> packages;
};

struct EffectState
{
    State state = State::Absent;
    Error error = Error::None;
    std::string detail; // for the log, English
};

// All of it can be called from any thread and none of it waits
void LoadList();                    // nothing while busy or when it is ready already
uint64_t Revision();                // changes whenever a new Get() would differ
Snapshot Get();
EffectState StateOf(const std::string& effect); // by file name, upper and lower case are the same
bool Install(size_t package, const std::string& effect); // false when busy or not in that package
bool Remove(const std::string& effect);                  // only what was installed from here
std::vector<std::string> TakeInstalled();                // finished well since the last call
} // namespace EvoReShadeStore
