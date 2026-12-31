#pragma once

// EVOLUTION-593: only as many generated frames as it takes to reach a number on the screen (45 real -> 60 shown). The screen
// asks for a picture every so often, always the same, and each one is made for its own moment between the two real frames around
// it; the real one is shown as it is when the moment is its own. Putting the missing ones in wherever they fit would show the
// right number too, but with the camera moving in uneven steps. No Windows here: times come in seconds, so it can be tested alone

#include <algorithm>
#include <cmath>
#include <cstdint>

struct EvoTargetPlan
{
    static constexpr uint32_t kMax = 3; // generated per real one
    uint32_t generated = 0;
    float phase[kMax] = {};             // 0: the previous real frame, 1: this one
    double due[kMax] = {};              // the moment of each one, in the game's time; shown at due + Delay()
    bool real = true;                   // whether this real frame is shown too
    double realDue = 0;
    double arrival = 0;                 // this real frame, in the evened out time of the game
};

// The game's thread: once per real frame, before generating
class EvoTargetClock
{
  public:
    // late: how far behind their moments the pictures are being shown
    EvoTargetPlan Frame(double now, double tick, bool restart, double late = 0)
    {
        EvoTargetPlan plan;
        const double gap = now - _last;
        _last = now;
        // The start, a pause, a load, or a frame so late that there is nothing sensible to put before it
        if (restart || _period <= 0 || gap > 0.1 || gap > 3 * _period + tick)
        {
            if (restart || _period <= 0 || gap > 0.1)
                _period = std::max(gap > 0 && gap <= 0.1 ? gap : tick, 1e-4);
            _time = now;
            return Only(plan, tick);
        }

        // The game's frames arrive unevenly even when it moves evenly: the time is evened out, following it closely enough
        const double error = now - (_time + _period);
        const double before = _time;
        _time = std::max(before + 0.25 * _period, before + _period + 0.2 * error);
        _period = std::clamp(_period + 0.04 * error, 1e-4, 0.1);

        // The game gets there on its own: nothing is missing. Two edges, so it isn't in and out all the time
        const double ratio = _period / tick;
        _held = _full ? (ratio > 1.012 ? _held + gap : 0) : (ratio < 1.004 ? _held + gap : 0);
        if (_held > 0.4)
            _full = !_full, _held = 0;
        if (_full)
            return Only(plan, tick);

        const double length = _time - before;
        const double close = std::min(0.0015, 0.1 * tick);
        plan.arrival = _time;
        plan.real = false;
        // The screen or the card can't take them all: one is left out, or they would pile up and hold the game more and more
        _rest -= gap;
        if (late > 1.5 * tick && _rest <= 0 && _next + tick <= _time + close)
            _next += tick, _rest = 0.05;
        while (_next <= _time + close)
        {
            if (_time - _next <= close || plan.generated == EvoTargetPlan::kMax)
            {
                plan.real = true;
                plan.realDue = _next;
                _next = plan.generated == EvoTargetPlan::kMax && _time - _next > close ? _time + tick : _next + tick;
                break;
            }
            plan.phase[plan.generated] = (float) std::clamp((_next - before) / length, 0.02, 0.98);
            plan.due[plan.generated++] = _next;
            _next += tick;
        }
        if (plan.generated == 0 && !plan.real) // every real frame shows something, a little early if need be
        {
            plan.real = true;
            plan.realDue = _next;
            _next += tick;
        }
        return plan;
    }
    double Period() const { return _period; }
    bool Full() const { return _full; }

  private:
    double _last = 0, _time = 0, _period = 0, _next = 0, _held = 0, _rest = 0;
    bool _full = false;

    EvoTargetPlan Only(EvoTargetPlan& plan, double tick)
    {
        plan.realDue = plan.arrival = _time;
        _next = _time + tick;
        return plan;
    }
};

// With the graphics card at its limit the game waits in its present for the card to be done with the frame before, now 25 ms and
// now 12, and it moved like that. While it is being held, it is let go on at an even pace instead: a little faster than its own,
// so that it is never what slows it down
class EvoTargetGate
{
  public:
    // now: when the wait was over. waited: how long it was. Returns when the game goes on
    double Release(double now, double waited)
    {
        const double gap = now - _last;
        if (gap > 0.1) // a pause, or the first
            _period = 0, _held = 0;
        else
            // Held several in a row it is this what slows it down, not the card: it catches up sooner
            _period = _period > 0 ? _period + (_row >= 6 ? 0.25 : 0.05) * (gap - _period) : gap;
        _held = waited > 0.0005 ? 8 : _held > 0 ? _held - 1 : 0;
        double go = now;
        if (_held > 0 && _period > 0)
            go = std::max(now, std::min(_last + 0.96 * _period, now + 0.5 * _period));
        _row = go > now + 0.0002 ? _row + 1 : 0;
        _last = go;
        return go;
    }

  private:
    double _last = -1, _period = 0;
    int _held = 0, _row = 0;
};

// The pictures are spread over the time the last real frames took, and the game waits for them to be shown: after a slow stretch
// (a load, the first frames) each one kept the other slow, for 15 seconds with the card idle. When the game's own work and the
// card's are both far shorter than that time, it is measured anew
class EvoPaceCheck
{
  public:
    // In seconds. average: of the last real frames, 0 while there are too few. took: this one. work: the game's, out of its
    // present. card: from the game's present to its pictures being made
    bool StartOver(double average, double took, double work, double card, bool vsync)
    {
        if (average <= 0)
            return false;
        if (_before > 0)
        {
            _failed = average < 0.9 * _before ? 0 : _failed + 1;
            _tried = average;
            _before = 0;
        }
        if (_failed >= 3) // something else holds it, a limit of the driver or of another program. Until it changes
        {
            if (std::fabs(average - _tried) < 0.3 * _tried)
                return false;
            _failed = 0;
        }
        const double able = std::max(work, card);
        if (vsync || work <= 0 || card <= 0 || std::min(average, took) < 1.4 * able)
        {
            _slow = 0;
            return false;
        }
        if (++_slow < 8 + 32 * _failed)
            return false;
        _slow = 0;
        _before = average;
        return true;
    }

  private:
    double _before = 0, _tried = 0;
    int _slow = 0, _failed = 0;
};

// The thread that hands the frames over: how long after its moment each one is shown. As little as lets them all be ready
class EvoTargetDelay
{
  public:
    // ready: when the pictures of this real frame were finished. full: the game gets there alone, there are none before the real one
    double Ready(double ready, double arrival, double period, bool full)
    {
        const double lag = std::clamp(ready - arrival, 0.0, 0.1);
        if (_lag < 0)
            _lag = lag;
        // The first one takes long (the generator gets ready then), and the game was held at that slow pace for seconds
        // while it was forgotten little by little: a few in a row much sooner than believed, and it starts over
        if (lag < _lag - std::max(0.5 * period, 0.02))
        {
            if (++_sooner >= 3)
                _lag = lag, _spread = 0, _delay = 0, _far = 0, _sooner = 0;
        }
        else
            _sooner = 0;
        const double off = std::fabs(lag - _lag);
        if (off < 0.5 * period || ++_far > 5) // a lone late one is not worth waiting for in all those after it
        {
            _lag += 0.06 * (lag - _lag);
            _spread += 0.06 * (off - _spread);
            if (off < 0.5 * period)
                _far = 0;
        }
        const double want = std::min((full ? 0.0 : period) + _lag + 2.0 * _spread + 0.0015, 0.15);
        // Changed little by little: a jump would be a stutter
        const double step = want - _delay;
        _delay = _delay <= 0 || std::fabs(step) > 0.05 ? want : _delay + std::clamp(step, -0.02 * period, 0.06 * period);
        return _delay;
    }

  private:
    double _lag = -1, _spread = 0, _delay = 0;
    int _far = 0, _sooner = 0;
};
