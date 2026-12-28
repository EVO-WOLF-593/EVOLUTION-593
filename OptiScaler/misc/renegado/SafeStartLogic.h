#pragma once
// optiscaler-renegado: the rules of the safe start, on their own so they can be tested
#include <algorithm>

namespace RenSafeStart
{
// EVOLUTION-593: two dangerous moments, each with its own note: the start of the game, over after some seconds of
// drawing, and the start of the generation, over after some seconds generating. Games that end themselves at once
// (Control) never tell us that they close, so nothing may wait for the exit
inline constexpr double kActiveSeconds = 5.0; // a bad start fails on the first frames
inline constexpr double kDrawingSeconds = 10.0;

enum class Step
{
    Watching, // the note stays
    Quiet,    // the game draws fine without generating: no note until it generates
    Good      // generation works: nothing more to watch
};

struct Watch
{
    double first = -1.0; // time of the first frame shown
    double last = -1.0;
    double active = 0.0; // seconds with frame generation running

    Step Frame(double now, bool fgActive)
    {
        if (first < 0.0)
            first = last = now;
        if (fgActive)
            active += std::clamp(now - last, 0.0, 0.25); // a loading stall doesn't count
        last = now;
        if (active >= kActiveSeconds)
            return Step::Good;
        return !fgActive && now - first >= kDrawingSeconds ? Step::Quiet : Step::Watching;
    }
};

// A clean exit before that. Nothing drawn and gone within seconds: the game only relaunched itself.
// Ten seconds of frames: the game started fine, also if the player only looked at its menu. Anything else counts as a failed start.
inline bool GoodOnExit(const Watch& watch, double lifetime)
{
    if (watch.first < 0.0)
        return lifetime < 10.0;
    return watch.last - watch.first >= 10.0;
}
} // namespace RenSafeStart
