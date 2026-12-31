#pragma once

// optiscaler-renegado: presets loaded from the menu. A chosen .ini is copied into <game>\reshade-presets (an untouched
// second copy in reshade-presets\originales) and ReShade is told to use it. Effects the preset needs and aren't on
// disk can be downloaded with the catalogue (misc/EvoReShadeStore.h).

#include <misc/EvoReShadeStore.h>

#include <filesystem>
#include <string>
#include <vector>

namespace RenReShadePresets
{
struct Entry
{
    std::filesystem::path path;
    std::string name; // UTF-8
    bool folder = false;
};

struct Place
{
    const char* key; // "downloads", "desktop", "documents", "game", or the drive ("C:")
    std::filesystem::path path;
};

enum class Result
{
    Ok,
    NotAPreset,
    Unreadable,
    Write
};

struct Effect
{
    std::string file;
    bool onDisk = false;
    bool notInCatalogue = false; // known once the catalogue has been read
    EvoReShadeStore::Error error = EvoReShadeStore::Error::None; // why its download failed
};

std::string Utf8(const std::filesystem::path& path);
std::vector<Place> Places();
std::vector<Entry> List(const std::filesystem::path& folder); // folders, then .ini files; sorted
std::vector<Entry> Saved();                                  // the presets already copied into the game

// Missing effects are downloaded first, and ReShade gets the preset when they are there
Result Import(const std::filesystem::path& source); // copies and uses it
Result Use(const std::filesystem::path& saved);      // one of Saved()
// Takes one of Saved() off the list: deletes the two copies in the game folder, never the file it came from.
// When it is the one in use, ReShade goes back to its own ReShadePreset.ini
bool Remove(const std::filesystem::path& saved, const std::string& reshadeIsUsing);

// The preset last used from here: its effects, and whether each is on disk. Looked at again once a second
std::filesystem::path Current();
void Adopt(const std::string& path); // ReShade still uses one of ours from an earlier session
std::vector<Effect> CurrentEffects();

void DownloadMissing(); // of the current preset; progress through Downloading()
bool Downloading();
std::string DownloadingName(); // the effect being downloaded
bool CatalogueFailed(); // the last download couldn't read the package list

void Tick(); // once a frame from the menu: runs the downloads
} // namespace RenReShadePresets
