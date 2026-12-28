#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <unordered_map>

// Which picture is the one without the HUD (phase 2.8). The game records its frame on several threads: nearly always the
// finished world is seen first, but about once a second the back buffer gets ahead, with an old frame in it (HUD, menu
// and all), and that frame came out wrong: the minimap flickered. The one that comes first most of the time is the good
// one; once it is known, any other is turned down and the good one is waited for.
class HudlessPick
{
  public:
    inline static std::atomic<uint32_t> TurnedDown { 0 }; // for the menu

    static constexpr uint32_t kLearn = 20;    // frames before anything is turned down
    static constexpr uint32_t kGiveUp = 12;   // frames without a good one: the game changed its pictures, learn again
    static constexpr uint32_t kShare = 4;     // a good one comes first at least a quarter as often as the best (they can alternate)

    // One candidate of a frame, in the order they are seen: true to take it
    bool Take(const void* picture, uint64_t frame)
    {
        if (frame != _frame)
        {
            if (_frame != 0 && !_taken && ++_missed >= kGiveUp)
                Forget();
            _frame = frame;
            _taken = false;
            _counted = false;
        }

        if (!_counted) // who came first
        {
            _counted = true;
            _frames++;
            if (++_first[picture] >= 240) // the old ones weigh less and less
                for (auto it = _first.begin(); it != _first.end();)
                    it = (it->second /= 2) == 0 ? _first.erase(it) : std::next(it);
        }

        if (_frames > kLearn)
        {
            uint32_t best = 0;
            for (const auto& [p, n] : _first)
                best = std::max(best, n);
            const auto it = _first.find(picture);
            if (it == _first.end() || it->second * kShare < best)
                return false;
        }

        _taken = true;
        _missed = 0;
        return true;
    }

    void Remove(const void* picture) { _first.erase(picture); }

    void Forget()
    {
        _first.clear();
        _frames = _missed = 0;
    }

  private:
    std::unordered_map<const void*, uint32_t> _first;
    uint64_t _frame = 0;
    uint32_t _frames = 0, _missed = 0;
    bool _taken = false, _counted = false;
};
