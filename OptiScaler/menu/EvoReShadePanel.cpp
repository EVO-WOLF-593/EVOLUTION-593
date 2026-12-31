#include "pch.h"
#include "EvoPanel.h"

#include <Config.h>
#include <misc/EvoReShade.h>
#include <misc/EvoReShadeStore.h>
#include <misc/renegado/ReShadeInstall.h>
#include <misc/renegado/ReShadePresets.h>
#include <menu/mesa/EvoMesa.h>

#include <imgui/imgui.h>

#include <algorithm>

// EVOLUTION-593: ReShade in our menu: installing it, presets, effects with their settings and the catalogue
namespace EvoPanel
{
namespace
{
namespace Store = EvoReShadeStore;
namespace Presets = RenReShadePresets;
namespace fs = std::filesystem;
using EvoMesa::L;

const ImVec4 kGood { 0.45f, 0.85f, 0.45f, 1.f }, kWarning { 1.f, 0.75f, 0.3f, 1.f };

std::string Lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char) std::tolower(c); });
    return s;
}

void Tip(const std::string& text)
{
    if (!text.empty() && ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", text.c_str());
}

const char* Why(Store::Error error)
{
    switch (error)
    {
    case Store::Error::Network:
        return L("no se pudo descargar, revisa la conexión", "couldn't be downloaded, check the connection");
    case Store::Error::BadFile:
        return L("la descarga no trae lo esperado", "the download isn't what was expected");
    case Store::Error::Write:
        return L("no se puede escribir en la carpeta del juego", "the game's folder can't be written to");
    default:
        return "";
    }
}

void OneSetting(const std::string& file, EvoReShade::Setting s)
{
    using Kind = EvoReShade::Setting::Kind;
    using Widget = EvoReShade::Setting::Widget;
    ImGui::PushID(s.name.c_str());
    bool changed = false;
    const bool limits = s.high > s.low;

    if (s.widget == Widget::Combo)
    {
        int chosen = (int) s.value[0];
        const auto item = [](void* data, int i) { return ((EvoReShade::Setting*) data)->items[i].c_str(); };
        if (ImGui::Combo(s.label.c_str(), &chosen, item, &s, (int) s.items.size()))
        {
            s.value[0] = chosen;
            changed = true;
        }
    }
    else if (s.kind == Kind::Bool)
    {
        for (uint32_t i = 0; i < s.count; ++i)
        {
            bool on = s.value[i] != 0;
            ImGui::PushID((int) i);
            if (ImGui::Checkbox(i + 1 == s.count ? s.label.c_str() : "", &on))
            {
                s.value[i] = on;
                changed = true;
            }
            ImGui::PopID();
            if (i + 1 < s.count)
                ImGui::SameLine();
        }
    }
    else if (s.kind == Kind::Float)
    {
        float v[4], low = (float) s.low, high = (float) s.high;
        for (int i = 0; i < 4; ++i)
            v[i] = (float) s.value[i];
        const float speed = s.step > 0 ? (float) s.step : limits ? (high - low) / 300.f : 0.01f;

        if (s.widget == Widget::Color)
            changed = s.count == 4 ? ImGui::ColorEdit4(s.label.c_str(), v) : ImGui::ColorEdit3(s.label.c_str(), v);
        else if (s.widget == Widget::Slider && limits)
            changed = ImGui::SliderScalarN(s.label.c_str(), ImGuiDataType_Float, v, s.count, &low, &high, "%.3f");
        else
            changed = ImGui::DragScalarN(s.label.c_str(), ImGuiDataType_Float, v, s.count, speed, limits ? &low : nullptr,
                                         limits ? &high : nullptr, "%.3f", ImGuiSliderFlags_AlwaysClamp);
        for (int i = 0; i < 4; ++i)
            s.value[i] = v[i];
    }
    else
    {
        ImS64 v[4], low = (ImS64) s.low, high = (ImS64) s.high;
        for (int i = 0; i < 4; ++i)
            v[i] = (ImS64) s.value[i];
        if (!limits && s.kind == Kind::Uint)
            high = UINT32_MAX;
        const bool bounded = limits || s.kind == Kind::Uint;

        if (s.widget == Widget::Slider && limits)
            changed = ImGui::SliderScalarN(s.label.c_str(), ImGuiDataType_S64, v, s.count, &low, &high);
        else
            changed = ImGui::DragScalarN(s.label.c_str(), ImGuiDataType_S64, v, s.count, 0.1f, bounded ? &low : nullptr,
                                         bounded ? &high : nullptr, nullptr, ImGuiSliderFlags_AlwaysClamp);
        for (int i = 0; i < 4; ++i)
            s.value[i] = (double) v[i];
    }

    Tip(s.tooltip);
    if (changed)
        EvoReShade::SetSetting(file, s);
    ImGui::PopID();
}

// The Windows folder picker can't open over a game: this one is drawn by us
void Browser(const char*& message)
{
    static fs::path folder;
    static std::vector<Presets::Entry> entries;
    static bool look = false;

    for (const auto& place : Presets::Places())
    {
        const std::string_view key = place.key;
        const char* name = key == "downloads" ? L("Descargas", "Downloads") : key == "desktop" ? L("Escritorio", "Desktop") : key == "documents" ? L("Documentos", "Documents")
                           : key == "game"    ? L("Juego", "Game")
                                              : place.key;
        if (ImGui::SmallButton(name))
        {
            folder = place.path;
            look = true;
        }
        ImGui::SameLine();
    }
    ImGui::NewLine();
    if (folder.empty())
        return;

    ImGui::TextDisabled("%s", Presets::Utf8(folder).c_str());
    fs::path next;
    if (ImGui::BeginChild("carpeta", { 0, ImGui::GetFontSize() * 10.f }, ImGuiChildFlags_Borders))
    {
        if (folder.has_relative_path() && ImGui::Selectable("[..]"))
            next = folder.parent_path();
        for (const auto& entry : entries)
        {
            if (!ImGui::Selectable((entry.folder ? "[" + entry.name + "]" : entry.name).c_str()))
                continue;
            if (entry.folder)
            {
                next = entry.path;
                continue;
            }
            switch (Presets::Import(entry.path))
            {
            case Presets::Result::Ok:
                message = nullptr;
                break;
            case Presets::Result::NotAPreset:
                message = L("Ese archivo no es un preset de ReShade", "That file isn't a ReShade preset");
                break;
            case Presets::Result::Unreadable:
                message = L("No se pudo leer ese archivo", "That file couldn't be read");
                break;
            default:
                message = L("No se puede escribir en la carpeta del juego", "The game's folder can't be written to");
            }
        }
    }
    ImGui::EndChild();

    if (!next.empty())
    {
        folder = next;
        look = true;
    }
    if (look)
        entries = Presets::List(folder);
    look = false;
}

void PresetControls(const EvoReShade::Snapshot& rs)
{
    static const char* message = nullptr;
    static std::vector<Presets::Entry> saved;
    static ULONGLONG lookedAt = 0;

    const auto current = Presets::Current();

    if (GetTickCount64() - lookedAt > 1000)
    {
        lookedAt = GetTickCount64();
        saved = Presets::Saved();
    }

    for (const auto& preset : saved)
    {
        ImGui::PushID(preset.name.c_str());
        if (ImGui::RadioButton(preset.name.c_str(), !current.empty() && preset.path.filename() == current.filename()))
            Presets::Use(preset.path);
        ImGui::SameLine();
        if (ImGui::SmallButton(L("Quitar", "Remove")))
        {
            Presets::Remove(preset.path, rs.preset);
            lookedAt = 0;
        }
        ImGui::PopID();
    }

    if (Presets::Downloading())
        ImGui::Text("%s %s", L("Descargando los efectos que faltan...", "Downloading the missing effects..."), Presets::DownloadingName().c_str());
    else if (!current.empty())
    {
        bool missing = false;
        for (const auto& effect : Presets::CurrentEffects())
        {
            if (effect.onDisk)
                continue;
            missing = true;
            ImGui::TextColored(kWarning, "%s %s%s%s", L("Falta", "Missing:"), effect.file.c_str(), effect.notInCatalogue ? L(": no está en el catálogo", ": not in the catalogue") : "",
                               effect.error != Store::Error::None ? (std::string(": ") + Why(effect.error)).c_str() : "");
        }
        if (Presets::CatalogueFailed())
            ImGui::TextColored(kWarning, "%s", L("No se pudo leer el catálogo: revisa la conexión", "The catalogue couldn't be read: check the connection"));
        if (missing && ImGui::Button(L("Descargar los que faltan", "Download the missing ones")))
            Presets::DownloadMissing();
    }

    if (message != nullptr)
        ImGui::TextColored(kWarning, "%s", message);
    if (ImGui::TreeNode(L("Cargar un preset (.ini)", "Load a preset (.ini)")))
    {
        Browser(message);
        ImGui::TreePop();
    }
}

void Catalogue()
{
    static Store::Snapshot store;
    static uint64_t revision = ~0ull;
    static char search[64] {};

    if (const uint64_t now = Store::Revision(); now != revision)
    {
        revision = now;
        store = Store::Get();
    }

    if (store.list != Store::List::Ready)
    {
        if (store.list == Store::List::Loading)
            ImGui::TextUnformatted(L("Leyendo el catálogo...", "Reading the catalogue..."));
        else if (ImGui::Button(L("Ver el catálogo de efectos", "See the catalogue of effects")))
            Store::LoadList();
        if (store.list == Store::List::Failed)
            ImGui::TextColored(kWarning, "%s", L("No se pudo leer: revisa la conexión", "It couldn't be read: check the connection"));
        return;
    }

    ImGui::InputTextWithHint("##buscar", L("Buscar un efecto", "Look for an effect"), search, sizeof(search));
    const std::string wanted = Lower(search);

    if (ImGui::BeginChild("catalogo", { 0, ImGui::GetFontSize() * 16.f }, ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeY))
    {
        for (size_t p = 0; p < store.packages.size(); ++p)
        {
            const auto& package = store.packages[p];
            const bool whole = wanted.empty() || Lower(package.name).find(wanted) != std::string::npos;
            if (!whole && std::none_of(package.effects.begin(), package.effects.end(), [&](const std::string& e)
                                       { return Lower(e).find(wanted) != std::string::npos; }))
                continue;

            if (!wanted.empty())
                ImGui::SetNextItemOpen(true, ImGuiCond_Appearing);
            ImGui::PushID((int) p);
            const bool opened = ImGui::TreeNode(package.name.c_str());
            Tip(package.description);
            if (opened)
            {
                for (const auto& effect : package.effects)
                {
                    if (!whole && Lower(effect).find(wanted) == std::string::npos)
                        continue;

                    ImGui::PushID(effect.c_str());
                    const auto state = Store::StateOf(effect);
                    ImGui::BeginDisabled(store.busy);
                    if (state.state == Store::State::Installed)
                    {
                        if (ImGui::SmallButton(L("Quitar", "Remove")) && Store::Remove(effect))
                            EvoReShade::Reload();
                    }
                    else if (ImGui::SmallButton(L("Instalar", "Install")))
                        Store::Install(p, effect);
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    if (state.state == Store::State::Installed)
                        ImGui::TextColored(kGood, "%s", effect.c_str());
                    else
                        ImGui::TextUnformatted(effect.c_str());
                    if (state.state == Store::State::Installing)
                    {
                        ImGui::SameLine();
                        ImGui::TextUnformatted(L("descargando...", "downloading..."));
                    }
                    else if (state.state == Store::State::Failed)
                    {
                        ImGui::SameLine();
                        ImGui::TextColored(kWarning, "%s", Why(state.error));
                    }
                    ImGui::PopID();
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
}

// Asks once more in the same place, a window over the game could be missed
void UninstallControls()
{
    namespace Install = RenReShadeInstall;
    static bool asking = false, failed = false;
    if (!Install::Present() || Install::Get().state == Install::State::Working)
        return;

    ImGui::Separator();
    if (!Install::CanUninstall())
    {
        ImGui::BeginDisabled();
        ImGui::Button(L("Desinstalar ReShade", "Uninstall ReShade"));
        ImGui::EndDisabled();
        ImGui::TextColored(kWarning, "%s", L("Falta DESINSTALAR-RESHADE.exe en la carpeta del juego", "DESINSTALAR-RESHADE.exe is missing from the game's folder"));
        return;
    }
    if (!asking)
    {
        if (ImGui::Button(L("Desinstalar ReShade", "Uninstall ReShade")))
            asking = true, failed = false;
        if (failed)
            ImGui::TextColored(kWarning, "%s", L("No se pudo: cierra el juego y abre DESINSTALAR-RESHADE.exe en su carpeta", "It couldn't be done: close the game and open DESINSTALAR-RESHADE.exe in its folder"));
        return;
    }

    ImGui::TextWrapped("%s", L("Se quitan ReShade, sus efectos y sus ajustes en cuanto cierres el juego. Va todo a la Papelera.",
                              "ReShade, its effects and its settings go as soon as you close the game. All of it to the Recycle Bin."));
    ImGui::BeginDisabled(Store::Get().busy);
    if (ImGui::Button(L("Sí, desinstalar", "Yes, uninstall")))
    {
        asking = false;
        failed = !Install::Uninstall();
        if (!failed)
            EvoReShade::SetOn(false);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(L("No, dejarlo", "No, leave it")))
        asking = false;
}
} // namespace

ReShadeView LookAtReShade()
{
    namespace Install = RenReShadeInstall;
    ReShadeView view;
    view.rs = EvoReShade::Get();
    Install::Tick();
    if (Install::Leaving())
        view.message = L("ReShade se desinstalará en cuanto cierres el juego", "ReShade will be uninstalled as soon as you close the game");
    else if (view.rs.status == EvoReShade::Status::Ready)
    {
        view.ready = true;
        Presets::Adopt(view.rs.preset);
        Presets::Tick();
        // While a preset's effects are being downloaded, ReShade is told once at the end
        if (!Store::TakeInstalled().empty() && !Presets::Downloading())
            EvoReShade::Reload();
    }
    else if (view.rs.status == EvoReShade::Status::NoAddons)
        view.message = L("Este ReShade no admite complementos: hace falta la versión \"with full add-on support\"",
                         "This ReShade takes no add-ons: it has to be the version \"with full add-on support\"");
    else if (view.rs.status == EvoReShade::Status::Waiting)
        view.message = State::Instance().swapchainApi == API::Vulkan
                           ? L("En los juegos de Vulkan, ReShade solo se ve con nuestro generador encendido", "In Vulkan games ReShade only shows with our generator on")
                           : L("Esperando a que ReShade dibuje...", "Waiting for ReShade to draw...");
    else if (const auto status = Install::Get(); status.state == Install::State::Working)
        view.message = L("Descargando ReShade de reshade.me...", "Downloading ReShade from reshade.me...");
    else if (Install::Present())
    {
        if (Config::Instance()->LoadReShade.value_or_default())
            view.message = L("ReShade instalado: reinicia el juego para usarlo", "ReShade installed: restart the game to use it");
        else
        {
            view.message = L("ReShade está instalado, pero apagado", "ReShade is installed, but off");
            view.button = L("Encender ReShade", "Turn ReShade on");
        }
    }
    else
    {
        view.message = L("Efectos de color, luz y nitidez para cualquier juego. Se descarga de reshade.me, su página oficial.",
                         "Colour, light and sharpness effects for any game. Downloaded from reshade.me, its official page.");
        view.button = L("Instalar ReShade", "Install ReShade");
        if (status.state == Install::State::Failed)
            view.message = status.error == Install::Error::Write ? L("No se puede escribir en la carpeta del juego", "The game's folder can't be written to")
                           : status.error == Install::Error::BadFile
                               ? L("El instalador de ReShade no es el esperado", "ReShade's installer isn't the expected one")
                               : L("No se pudo descargar ReShade: revisa la conexión", "ReShade couldn't be downloaded: check the connection");
    }
    return view;
}

void PressReShadeButton()
{
    if (RenReShadeInstall::Present())
        RenReShadeInstall::Enable();
    else
        RenReShadeInstall::Start();
}

std::string PresetName()
{
    const auto current = Presets::Current();
    return current.empty() ? std::string() : Presets::Utf8(current.stem());
}

void NextPreset(int step)
{
    const auto saved = Presets::Saved();
    if (saved.empty())
        return;
    const auto current = Presets::Current().filename();
    const int count = (int) saved.size();
    int at = -1;
    for (int i = 0; i < count; ++i)
        if (!current.empty() && saved[i].path.filename() == current)
            at = i;
    Presets::Use(saved[at < 0 ? (step > 0 ? 0 : count - 1) : (at + step + count) % count].path);
}

void RenderReShadePresets(const EvoReShade::Snapshot& rs) { PresetControls(rs); }

void RenderReShadeCatalogue() { Catalogue(); }

void RenderReShadeUninstall() { UninstallControls(); }

void RenderReShadeEffect(const EvoReShade::Snapshot& rs, const std::string& file)
{
    if (rs.watched != file)
        return;
    if (rs.settings.empty())
        ImGui::TextDisabled("%s", L("Este efecto no tiene ajustes", "This effect has no settings"));
    else if (ImGui::Button(L("Volver a los de fábrica", "Back to the factory's")))
        EvoReShade::ResetSettings(file);

    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.55f);
    std::string category;
    for (const auto& s : rs.settings)
    {
        if (s.category != category && !s.category.empty())
            EvoMesa::Heading(s.category.c_str());
        category = s.category;
        OneSetting(file, s);
    }
    ImGui::PopItemWidth();
}
} // namespace EvoPanel
