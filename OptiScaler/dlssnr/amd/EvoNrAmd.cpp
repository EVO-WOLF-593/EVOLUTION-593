#include "pch.h"
#include "EvoNrAmd.h"

#include <Config.h>
#include <State.h>
#include <Util.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace EvoNrAmd
{
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

struct Setting
{
    std::string section, key, value;
    bool operator==(const Setting&) const = default;
};

static fs::path Game() { return Util::ExePath().parent_path(); }
static fs::path File() { return Game() / L"dlssnr-amd.ini"; }
static std::string chosen; // the network; empty: what the file says
static std::vector<Setting> written, waiting;
static Clock::time_point changed, turnedOn;
static bool wasOn = false;

static std::string Trim(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

static std::vector<std::string> Lines()
{
    std::vector<std::string> lines;
    std::ifstream in(File(), std::ios::binary);
    for (std::string line; std::getline(in, line);)
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

// Only the values change: its explanations stay. Written apart and moved in one go, the plugin never reads half a file
static bool Write(const std::vector<Setting>& settings)
{
    auto lines = Lines();
    if (lines.empty())
        return false;
    std::vector<bool> done(settings.size());
    std::vector<std::string> out;
    std::string section;
    const auto finish = [&] // what the section lacked goes at its end
    {
        for (size_t i = 0; i < settings.size(); i++)
            if (!done[i] && settings[i].section == section)
            {
                out.push_back(settings[i].key + " = " + settings[i].value);
                done[i] = true;
            }
    };
    for (auto& line : lines)
    {
        if (!line.empty() && line[0] == '[')
        {
            finish();
            section = line.substr(1, line.find(']') - 1);
        }
        else if (const size_t equal = line.find('='); equal != std::string::npos && line[0] != ';')
        {
            const auto key = Trim(line.substr(0, equal));
            for (size_t i = 0; i < settings.size(); i++)
                if (settings[i].section == section && settings[i].key == key)
                {
                    line = key + " = " + settings[i].value;
                    done[i] = true;
                }
        }
        out.push_back(line);
    }
    finish();

    const auto file = File(), apart = fs::path(file.wstring() + L".nuevo");
    {
        std::ofstream to(apart, std::ios::binary | std::ios::trunc);
        for (const auto& line : out)
            to << line << "\r\n";
        if (!to.flush())
            return false;
    }
    if (MoveFileExW(apart.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING))
        return true;
    std::error_code ec;
    fs::remove(apart, ec);
    return false;
}

static std::string Read(const std::string& section, const std::string& key)
{
    std::string in;
    for (const auto& line : Lines())
        if (!line.empty() && line[0] == '[')
            in = line.substr(1, line.find(']') - 1);
        else if (const size_t equal = line.find('='); in == section && equal != std::string::npos && Trim(line.substr(0, equal)) == key)
            return Trim(line.substr(equal + 1));
    return "";
}

// Our settings in the plugin's words. The keys, ranges and meanings are the ones its own file explains
static std::vector<Setting> Wanted()
{
    auto& c = *Config::Instance();
    const auto number = [](float v, float low, float high) { return std::format("{:.2f}", std::clamp(v, low, high)); };
    const auto flag = [](bool v) { return std::string(v ? "1" : "0"); };
    // Without an upscaler in the game there is only the finished picture
    const auto input = c.FGInput.value_or_default();
    const bool finished = input == FGInput::Plugin || (input == FGInput::NoFG && c.EvoSmoothEnabled.value_or_default() && State::Instance().currentFeature == nullptr);
    const uint32_t passes = std::clamp(c.NvNrPasses.value_or_default(), 1u, 3u);

    std::vector<Setting> all {
        { "RenoDX", "Enabled", "1" }, // its default way of handing over the picture
        { "RenoDX", "NeuralUplift", flag(c.NvNrEnabled.value_or_default()) },
        { "RenoDX", "NRHookPoint", finished ? "2" : c.NvNrBeforeUpscale.value_or_default() ? "1" : "0" },
        { "RenoDX", "NRIntensity", number(c.NvNrIntensity.value_or_default(), 0, 2) },
        { "RenoDX", "NRStyle", std::to_string(std::min(c.NvNrStyle.value_or_default(), 2u)) },
        { "RenoDX", "NRLocalTone", number(c.NvNrTone.value_or_default(), 0, 2) },
        { "RenoDX", "NRLocalStructure", number(c.NvNrStructure.value_or_default(), 0, 2) },
        { "RenoDX", "NRSkinStructure", number(c.NvNrSkin.value_or_default(), -1, 1) },
        { "RenoDX", "NRAutoMask", flag(c.NvNrAutoMask.value_or_default()) },
        { "RenoDX", "NRPasses", std::to_string(passes) },
        { "RenoDX", "NRTransferStrength", number(c.NvNrTransfer.value_or_default(), 0, 1) },
        { "RenoDX", "NRColorStrength", number(c.NvNrColour.value_or_default(), 0, 1) },
        { "RenoDX", "NRResolutionScale", number(c.NvNrModelScale.value_or_default(), 0.33f, 1) },
        { "RenoDX", "NRDetailStability", c.NvNrStabilize.value_or_default() ? "2" : "1" },
        { "Inspect", "Compare", c.NvNrCompare.value_or_default() ? "2" : "0" },
        // One menu and one set of keys, ours: a change made in its own menu would leave our settings without effect, and
        // F5 (its screenshots) is many games' quick save
        { "NRControl", "MenuKey", "" },
        { "RenoDX", "NRToggleKey", "" },
        { "RenoDX", "NRScreenshotKey", "" },
        { "Network", "Hotkey", "" },
        { "Network", "Sound", "0" },
        { "Preprocess", "Hotkey", "" },
    };
    const auto pass = [&](const std::string& n, auto& style, auto& intensity, auto& tone, auto& structure, auto& skin, auto& mask)
    {
        all.push_back({ "RenoDX", "NRPass" + n + "FollowPass1", "0" });
        all.push_back({ "RenoDX", "NRPass" + n + "Style", std::to_string(std::min(style.value_or_default(), 2u)) });
        all.push_back({ "RenoDX", "NRPass" + n + "Intensity", number(intensity.value_or_default(), 0, 2) });
        all.push_back({ "RenoDX", "NRPass" + n + "LocalTone", number(tone.value_or_default(), 0, 2) });
        all.push_back({ "RenoDX", "NRPass" + n + "Structure", number(structure.value_or_default(), 0, 2) });
        all.push_back({ "RenoDX", "NRPass" + n + "Skin", number(skin.value_or_default(), -1, 1) });
        all.push_back({ "RenoDX", "NRPass" + n + "AutoMask", flag(mask.value_or_default()) });
    };
    if (passes > 1)
        pass("2", c.NvNrPass2Style, c.NvNrPass2Intensity, c.NvNrPass2Tone, c.NvNrPass2Structure, c.NvNrPass2Skin, c.NvNrPass2AutoMask);
    if (passes > 2)
        pass("3", c.NvNrPass3Style, c.NvNrPass3Intensity, c.NvNrPass3Tone, c.NvNrPass3Structure, c.NvNrPass3Skin, c.NvNrPass3AutoMask);
    if (!chosen.empty())
        all.push_back({ "Network", "Model", chosen });
    return all;
}

void BeforeLoad()
{
    waiting = Wanted();
    if (Write(waiting))
        written = waiting;
    else
        LOG_WARN("Neural Rendering for Radeon: dlssnr-amd.ini could not be written");
}

bool Here()
{
    static bool here = false;
    if (!here)
        here = GetModuleHandleW(L"dlssnr-amd.asi") != nullptr;
    return here;
}

void Sync()
{
    if (!Here())
        return;
    const bool on = Config::Instance()->NvNrEnabled.value_or_default();
    const auto now = Clock::now();
    if (on && !wasOn)
        turnedOn = now;
    wasOn = on;

    auto wanted = Wanted();
    if (wanted != waiting) // a knob still turning is written once, when it rests
    {
        waiting = std::move(wanted);
        changed = now;
    }
    if (waiting == written || now - changed < std::chrono::milliseconds(250))
        return;
    if (Write(waiting))
        written = waiting;
    else
        changed = now + std::chrono::seconds(2); // in use or read-only: later
}

const std::vector<Network>& Networks()
{
    static const std::vector<Network> found = []
    {
        std::vector<Network> list;
        const auto data = Game() / L"dlssnr-amd";
        const auto has = [&](const wchar_t* name)
        {
            std::error_code ec;
            return fs::exists(data / (std::wstring(name) + L".bin"), ec) || fs::exists(data / (std::wstring(name) + L"_RDNA4.bin"), ec);
        };
        if (has(L"CC_SMALL_FP8_OPTIMIZED"))
            list.push_back({ "CC_SMALL_FP8_OPTIMIZED", "FP8, acelerada", "FP8, made faster" });
        if (has(L"CC_SMALL_FP8"))
            list.push_back({ "CC_SMALL_FP8", "FP8, original", "FP8, original" });
        if (has(L"CC_SILVER_AARDWOLD_OPTIMIZED"))
            list.push_back({ "CC_SILVER_AARDWOLD_OPTIMIZED", "Grande, acelerada", "Large, made faster" });
        if (has(L"CC_SILVER_AARDWOLD"))
            list.push_back({ "CC_SILVER_AARDWOLD", "Grande, original", "Large, original" });
        return list;
    }();
    return found;
}

std::string Chosen()
{
    if (chosen.empty())
        chosen = Read("Network", "Model");
    return chosen;
}
void Choose(const char* name) { chosen = name; }

bool Fresh() { return wasOn && Clock::now() - turnedOn < std::chrono::seconds(60); }
} // namespace EvoNrAmd
