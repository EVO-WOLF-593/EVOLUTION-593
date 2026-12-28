// EVOLUTION-593: test of the clock that fills in up to a number of frames (EvoTarget.h), with made up games. No Windows, no graphics card
#include "../../OptiScaler/framegen/evoswapchain/EvoTarget.h"
#include <cstdio>
#include <random>
#include <vector>
#include <functional>

static void Run(const char* name, double target, std::function<double(int, double)> frameMs, double noiseMs, double genMs)
{
    std::mt19937 rng(5);
    std::normal_distribution<double> noise(0, noiseMs / 1000);
    EvoTargetClock clock;
    EvoTargetDelay delay;
    const double tick = 1 / target;
    double sim = 1, before = 1, shownLast = 0, contentLast = 0;
    std::vector<double> gaps, steps;
    int shown = 0, real = 0, late = 0, frames = 0, startShown = 0;
    double latency = 0, start = 0;
    for (int k = 0; sim < 31; k++)
    {
        double ms = std::max(frameMs(k, sim), 1000 / target) / 1000;
        before = sim;
        sim += ms;                                 // when the game really is, and what the picture shows
        const double now = sim + std::fabs(noise(rng)); // when it reaches us
        auto p = clock.Frame(now, tick, k == 0);
        const double d = delay.Ready(now + genMs / 1000 * (1 + 0.2 * p.generated) + std::fabs(noise(rng)) * 0.5, p.arrival, clock.Period(), clock.Full());
        const double ready = now + genMs / 1000;
        auto show = [&](double due, double content)
        {
            double at = due + d;
            if (ready > at) at = ready, late += sim > 3;
            if (at < shownLast) at = shownLast;
            if (sim > 3)
            {
                if (!start) start = at;
                gaps.push_back((at - shownLast) * 1000);
                steps.push_back(((content - contentLast) - (at - shownLast)) * 1000); // how far the picture is from where it should be
                shown++; latency += at - content;
            }
            shownLast = at, contentLast = content;
        };
        for (uint32_t i = 0; i < p.generated; i++) show(p.due[i], before + p.phase[i] * (sim - before));
        if (p.real) show(p.realDue, sim), real += sim > 3;
        frames += sim > 3;
    }
    const double s = shownLast - start;
    double worst = 0, sum = 0, sq = 0; int bad = 0;
    for (double g : gaps) { worst = std::max(worst, g); if (std::fabs(g - 1000 * tick) > 2) bad++; }
    for (double x : steps) sq += x * x;
    printf("%-34s reales %5.1f  pantalla %6.1f  reales mostrados %3.0f%%  separacion rara %4.1f%%  peor %5.1f ms  desajuste %4.2f ms  tarde %4.1f%%  retraso %4.1f ms\n",
           name, frames / s, shown / s, 100.0 * real / frames, 100.0 * bad / gaps.size(), worst, std::sqrt(sq / steps.size()), 100.0 * late / shown, 1000 * latency / shown);
}

int main()
{
    {
        // The first frame takes 180 ms while the generator gets ready: how many frames until the wait is a normal one again
        EvoTargetDelay delay;
        double first = delay.Ready(0.1, 0, 0.0167, false), d = first;
        int k = 0;
        while (k < 500 && (d = delay.Ready(0.006, 0, 0.0167, false)) > 0.03) k++;
        printf("arranque lento: espera %.0f ms, normal (%.0f ms) tras %d fotogramas\n", first * 1000, d * 1000, k + 1);
    }
    auto fixed = [](double fps) { return [=](int, double) { return 1000 / fps; }; };
    std::mt19937 r(9);
    std::normal_distribution<double> n(0, 1);
    for (double noise : { 0.1, 1.0 })
    {
        printf("--- irregularidad %.1f ms\n", noise);
        for (double f : { 20., 30., 40., 45., 50., 55., 59., 60., 90. })
        {
            char name[40]; sprintf(name, "%.0f -> 60", f);
            Run(name, 60, fixed(f), noise, 4);
        }
        Run("45-50 variable -> 60", 60, [&](int, double t) { return 1000 / (47.5 + 2.5 * std::sin(t * 1.5)) + 0.7 * n(r); }, noise, 4);
        Run("45, tiron de 60 ms cada 3 s -> 60", 60, [](int k, double) { return k % 135 == 134 ? 60. : 1000 / 45.; }, noise, 4);
        Run("de 60 a 40 y vuelta -> 60", 60, [](int, double t) { return std::fmod(t, 6) < 3 ? 1000 / 60. : 25.; }, noise, 4);
        Run("70 -> 144", 144, fixed(70), noise, 3);
        Run("50 -> 200", 200, fixed(50), noise, 3);
    }
}
