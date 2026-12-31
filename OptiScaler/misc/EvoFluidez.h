#pragma once

#include <misc/EvoPaths.h>
#include <misc/EvoCarga.h>
#include <misc/renegado/EscribirAparte.h>
#include <Util.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <map>
#include <string>

// EVOLUTION-593: one line a second in EVOLUTION-593\Analisis\fluidez.txt while a frame generator is in use, to find out
// afterwards what a drop came from: the game, the graphics card, the generator or a pause. The run before is kept as
// fluidez_anterior.txt. Called once per real frame, always from the thread that presents
class EvoFluidez
{
  public:
    // From the bridge of the Vulkan games (EvoVkBridge.h), since the line before
    static inline std::atomic<uint32_t> Remade { 0 };   // shared textures made again, for a change of size or format
    static inline std::atomic<uint32_t> Ahead { 0 };    // presents with a later frame already being recorded
    static inline std::atomic<uint32_t> Unseen { 0 };   // presents whose frame had to be guessed
    static inline std::atomic<uint32_t> Extra { 0 };    // uses of the upscaler besides the one of the frame shown
    static inline std::atomic<uint32_t> Again { 0 };    // frames the generator started again with: they show no new picture
    static inline std::atomic<uint32_t> Missing { 0 };  // frames without depth or motion

    // why: nullptr when the frame was sent to the generator. presentMs: how long the last present held the game
    void Frame(const char* why, uint32_t generated, uint32_t wanted, double presentMs, double generatorMs, double upscalerMs)
    {
        const double now = Util::MillisecondsNow();
        if (_start == 0.0)
            _start = _last = _second = now;
        const double frame = now - _last;
        _last = now;

        _frames++;
        _shown += 1 + generated;
        _held += presentMs;
        if (frame > _worst)
            _worst = frame, _worstHeld = presentMs;
        if (why != nullptr)
            _why[why]++;
        else if (generated < wanted)
            _why["generados de menos"]++;
        _generator = std::max(_generator, generatorMs);
        _upscaler = std::max(_upscaler, upscalerMs);

        if (now - _second < 1000.0)
            return;
        Write(now);
        _second = now;
        _frames = _shown = 0;
        _held = _worst = _worstHeld = _generator = _upscaler = 0.0;
        _why.clear();
    }

  private:
    double _start = 0.0, _last = 0.0, _second = 0.0;
    double _held = 0.0, _worst = 0.0, _worstHeld = 0.0, _generator = 0.0, _upscaler = 0.0;
    uint32_t _frames = 0, _shown = 0;
    std::map<std::string, uint32_t> _why;
    RenEscribirAparte* _file = nullptr; // lives as long as the game

    void Write(double now)
    {
        if (_file == nullptr)
        {
            // The game never waits for the disk: a thread of its own prepares the folder and writes
            _file = new RenEscribirAparte;
            _file->Add("segundo | reales/s | en pantalla/s | peor fotograma ms (de ellos, esperando al presentar) | espera media ms | "
                       "generador ms | escalador ms | grafica % | procesador % | memoria grafica MB | avisos\n");
            _file->Start([]() -> std::filesystem::path
                         {
                             std::error_code ec;
                             const auto folder = Evo::DataRoot(Util::ExePath().parent_path()) / L"Analisis";
                             std::filesystem::create_directories(folder, ec);
                             std::filesystem::rename(folder / L"fluidez.txt", folder / L"fluidez_anterior.txt", ec);
                             return folder / L"fluidez.txt";
                         });
        }
        EvoCarga::Start();
        const auto value = [](float v) { return v >= 0.f ? std::format("{:.0f}", v) : std::string("-"); };
        const double s = (now - _second) / 1000.0;
        std::string notes;
        for (const auto& [name, count] : _why)
            notes += std::format(" {} x{};", name, count);
        for (auto [name, counter] : { std::pair { "texturas rehechas", &Remade }, std::pair { "juego adelantado", &Ahead },
                                      std::pair { "envio no visto", &Unseen }, std::pair { "escalador usado de mas", &Extra },
                                      std::pair { "generador desde cero", &Again }, std::pair { "sin profundidad o movimiento", &Missing } })
            if (const auto count = counter->exchange(0); count > 0)
                notes += std::format(" {} x{};", name, count);
        _file->Add(std::format("{:.0f} | {:.0f} | {:.0f} | {:.1f} ({:.1f}) | {:.1f} | {:.2f} | {:.2f} | {} | {} | {} |{}\n", (now - _start) / 1000.0,
                             _frames / s, _shown / s, _worst, _worstHeld, _held / _frames, _generator, _upscaler, value(EvoCarga::Gpu),
                             value(EvoCarga::Cpu), value(EvoCarga::VramMb), notes));
    }
};
