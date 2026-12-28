#pragma once
// optiscaler-renegado: one-click settings for games without frame generation, and their undo
#include <Config.h>

namespace RenSolutions
{
enum class Profile
{
    Evo,  // EVOLUTION-593 makes the frames
    Game, // the game's own frame generation, or none
};

enum class Fix
{
    HudFix,
    D3D11Level,
};

bool Apply(Profile profile, bool dx11, bool nvidia);
bool Set(Fix fix, bool on);

// EVOLUTION-593: who makes the frames, from the next start on. The two can't share a game's screen: with ours the game's
// DLSSG stays asleep (it still hands over its image without the HUD), with the game's ours stays out of the way
enum class Generator
{
    Evo,
    Game,
    Other, // a combination of before, with a generator that is no longer offered; Simplify turns it into one of the two
};

// The two choices are the only ones: any other input and output of an earlier version becomes one of them
void Simplify();
Generator Chosen(); // the one saved, for the next start
Generator Running();
bool Choose(Generator generator);
bool CanUndo();
bool Undo();
} // namespace RenSolutions
