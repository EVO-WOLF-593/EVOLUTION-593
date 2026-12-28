#include "pch.h"
#include "Solutions.h"
#include "SafeStart.h"
#include "UndoFile.h"

#include <State.h>
#include <Util.h>
#include <magic_enum.hpp>

namespace
{
// The undo notes; those written under the earlier name (renegado) take the new one, so an undo still works
std::filesystem::path File()
{
    const auto folder = Util::ExePath().parent_path();
    const auto file = folder / L"evolution-593-deshacer.ini", old = folder / L"renegado-deshacer.ini";
    std::error_code ec;
    if (!std::filesystem::exists(file, ec) && std::filesystem::exists(old, ec))
        std::filesystem::rename(old, file, ec);
    return file;
}

// Every setting a profile or a fix touches
template <class Visit> void ForEach(Visit&& visit)
{
    auto config = Config::Instance();
    visit("FGInput", config->FGInput);
    visit("FGOutput", config->FGOutput);
    visit("FGEnabled", config->FGEnabled);
    visit("EvoGenerator", config->FGEvoGenerator);
    visit("HUDFix", config->FGHUDFix);
    visit("HUDFixExtended", config->FGHUDFixExtended);
    visit("HUDFixImmediate", config->FGImmediateCapture);
    visit("DebugView", config->FGXeFGDebugView);
    visit("ForceBorderless", config->FGXeFGForceBorderless);
    visit("D3D11FeatureLevelElevation", config->D3D11FeatureLevelElevation);
    visit("Dx11Upscaler", config->Dx11Upscaler);
}

template <class T> std::string Text(const std::optional<T>& value)
{
    if (!value.has_value())
        return "auto";
    if constexpr (std::is_same_v<T, bool>)
        return *value ? "true" : "false";
    else
        return std::string(magic_enum::enum_name(*value));
}

template <class Option> void Restore(Option& option, const std::string& text)
{
    using T = typename std::remove_reference_t<decltype(option.value_for_config())>::value_type;
    std::optional<T> value;
    if constexpr (std::is_same_v<T, bool>)
    {
        if (text == "true" || text == "false")
            value = text == "true";
    }
    else if (auto parsed = magic_enum::enum_cast<T>(text))
        value = *parsed;
    option = value;
}

// What the ini has now, kept so the last change can be taken back
bool Remember()
{
    RenUndo::Values values;
    ForEach([&](const char* key, auto& option) { values[key] = Text(option.value_for_config()); });
    return RenUndo::Write(File(), values);
}

bool Save()
{
    RenSafeStart::Clear(); // new settings get a new try
    return Config::Instance()->SaveIni();
}
} // namespace

namespace RenSolutions
{
// A game without an upscaler has the finder in the plugins folder, put there by the installer: only it can feed our
// generator there. With the upscaler as the input it would wait for ever (Watch Dogs)
static bool FinderInstalled()
{
    std::error_code ec;
    return std::filesystem::exists(
        std::filesystem::path(Config::Instance()->PluginPath.value_or(L"plugins")) / L"MFGUnlocker.asi", ec);
}

static void SetEvo()
{
    auto config = Config::Instance();
    const bool finder = config->CustomFGInput.has_value() || FinderInstalled();
    config->FGInput = finder ? FGInput::Plugin : FGInput::Upscaler;
    config->FGOutput = FGOutput::FSRFG; // its swapchain shows the frames ours makes
    config->FGEvoGenerator = true;
    if (finder)
        config->LoadAsiPlugins = true;
}

static void SetGame()
{
    Config::Instance()->FGInput = FGInput::NoFG;
    Config::Instance()->FGOutput = FGOutput::NoFG;
}

bool Apply(Profile profile, bool dx11, bool nvidia)
{
    if (!Remember())
        return false;

    auto config = Config::Instance();
    if (profile == Profile::Game)
    {
        SetGame();
        return Save();
    }

    SetEvo();
    config->FGEnabled = true;

    // The gentle start: none of the settings that can crash or draw marks on screen
    config->FGHUDFix = false;
    config->FGHUDFixExtended = false;
    config->FGImmediateCapture = false;
    config->FGXeFGDebugView = false;
    config->FGXeFGForceBorderless = std::optional<bool> {};

    // A DX11 game reaches frame generation only when its upscaler runs on DX12
    if (dx11 && config->FGInput.value_or_default() == FGInput::Upscaler)
        config->Dx11Upscaler = nvidia ? Upscaler::DLSS_on12 : Upscaler::FFX_on12;

    return Save();
}

bool Set(Fix fix, bool on)
{
    if (!Remember())
        return false;

    auto config = Config::Instance();
    switch (fix)
    {
    case Fix::HudFix:
        config->FGHUDFix = on;
        break;
    case Fix::D3D11Level:
        config->D3D11FeatureLevelElevation = on;
        break;
    }
    return Save();
}

static Generator Which(FGInput input, FGOutput output)
{
    if (input == FGInput::NoFG && output == FGOutput::NoFG)
        return Generator::Game;
    // The input is only where the depth and motion come from: the upscaler, the finder, or the game's own frame generation
    return output == FGOutput::FSRFG && input != FGInput::NoFG && input != FGInput::NvngxFG && input != FGInput::ForceXeLL
               ? Generator::Evo
               : Generator::Other;
}

void Simplify()
{
    auto config = Config::Instance();
    const auto input = config->FGInput.value_or_default();
    const auto output = config->FGOutput.value_or_default();
    if (input == FGInput::ForceXeLL) // not a generator: XeLL without frame generation, set for this run only
        return;

    if (Which(input, output) == Generator::Evo)
    {
        const bool withoutFinder = input == FGInput::Upscaler && FinderInstalled();
        if (config->FGEvoGenerator.value_or_default() && !withoutFinder)
            return;
        config->FGEvoGenerator = true;
        if (withoutFinder)
            SetEvo();
        config->SaveFrameGenChoice();
        return;
    }
    if (Which(input, output) == Generator::Game)
        return;

    // Without an output nothing was generated by us, and XeFG to XeFG was the game's own. The rest made frames: ours do now
    const bool game = input == FGInput::NoFG || (output == FGOutput::NoFG && input != FGInput::NvngxFG) ||
                      (input == FGInput::XeFG && output == FGOutput::XeFG);
    LOG_INFO("EVOLUTION-593: frame generation {} / {} is no longer offered, now {}", magic_enum::enum_name(input),
             magic_enum::enum_name(output), game ? "the game's own" : "EVOLUTION-593");
    if (game)
        SetGame();
    else
        SetEvo();
    config->SaveFrameGenChoice();
}

Generator Chosen()
{
    return Which(Config::Instance()->FGInput.value_or_default(), Config::Instance()->FGOutput.value_or_default());
}

Generator Running() { return Which(State::Instance().activeFgInput, State::Instance().activeFgOutput); }

bool Choose(Generator generator)
{
    if (generator == Generator::Other || !Remember())
        return false;

    auto config = Config::Instance();
    if (generator == Generator::Evo)
    {
        SetEvo();
        config->FGEnabled = true;
    }
    else
        SetGame();
    return Save();
}

bool CanUndo()
{
    std::error_code ec;
    return std::filesystem::exists(File(), ec);
}

bool Undo()
{
    const auto values = RenUndo::Read(File());
    if (values.empty())
        return false;

    ForEach(
        [&](const char* key, auto& option)
        {
            if (const auto found = values.find(key); found != values.end())
                Restore(option, found->second);
        });

    if (!Save())
        return false;
    std::error_code ec;
    std::filesystem::remove(File(), ec);
    return true;
}
} // namespace RenSolutions
