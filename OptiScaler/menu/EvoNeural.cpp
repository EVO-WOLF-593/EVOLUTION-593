#include "pch.h"
#include "EvoPanel.h"

#include <Config.h>
#include <dlssnr/nvidia/NrNvidiaBridge.h>
#include <dlssnr/amd/EvoNrAmd.h>
#include <menu/mesa/EvoMesa.h>

#include <imgui/imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <string>

// optiscaler-renegado: the Neural Rendering page on NVIDIA cards (dlssnr/nvidia)
namespace EvoPanel
{
static const ImVec4 kGood { 0.45f, 0.85f, 0.45f, 1.f }, kDim { 0.6f, 0.6f, 0.6f, 1.f };

static const char* NrL(const char* english, const char* spanish) { return EvoMesa::L(spanish, english); }

static std::string Format(const char* format, ...)
{
    char text[512];
    va_list values;
    va_start(values, format);
    vsnprintf(text, sizeof text, format, values);
    va_end(values);
    return text;
}

static void WrappedText(const ImVec4& colour, const char* text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, colour);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

static void WrappedTooltip(const char* format, const char* text) { ImGui::SetItemTooltip(format, text); }
static void SectionTitle(const char* title) { EvoMesa::Heading(title); }

static std::string KeyName(int key)
{
    char name[64] {};
    if (key >= VK_F1 && key <= VK_F24)
        return Format("F%d", key - VK_F1 + 1);
    const LONG scan = (LONG) MapVirtualKeyA((UINT) key, MAPVK_VK_TO_VSC) << 16;
    return GetKeyNameTextA(scan, name, sizeof name) > 0 ? name : Format("0x%02X", key);
}

bool ToggleNeuralRendering()
{
    if (!NrNvBridge::Supported() && !EvoNrAmd::Here())
        return false;
    auto& enabled = Config::Instance()->NvNrEnabled;
    enabled = !enabled.value_or_default();
    return true;
}

// The page on Radeon: what DLSSNR-AMD has of ours (dlssnr/amd)
static void RenderRadeon()
{
    auto& cfg = *Config::Instance();
    const auto slider = [](const char* label, const char* id, CustomOptional<float>& option, float low, float high)
    {
        ImGui::TextUnformatted(label);
        ImGui::SetNextItemWidth(-ImGui::GetFontSize());
        float value = option.value_or_default();
        if (ImGui::SliderFloat(id, &value, low, high, "%.2f", ImGuiSliderFlags_AlwaysClamp))
            option = value;
    };

    SectionTitle(NrL("Network", "Red"));
    const auto now = EvoNrAmd::Chosen();
    for (const auto& network : EvoNrAmd::Networks())
        if (ImGui::RadioButton(NrL(network.english, network.spanish), now == network.name))
            EvoNrAmd::Choose(network.name);
    WrappedText(kDim, NrL("Changing it takes a while: the game goes on with the previous one until it is ready.",
                          "Cambiarla tarda un poco: el juego sigue con la anterior hasta que está lista."));
    ImGui::TextUnformatted(NrL("Its resolution", "Su resolución"));
    const float scale = cfg.NvNrModelScale.value_or_default();
    for (const float option : { 1.0f, 0.75f, 0.67f, 0.5f })
    {
        ImGui::SameLine();
        if (ImGui::RadioButton(Format("%.0f%%##amdScale", option * 100.f).c_str(), std::fabs(scale - option) < 0.005f))
            cfg.NvNrModelScale = option;
    }

    SectionTitle(NrL("Picture", "Imagen"));
    const char* const styles[3] = { NrL("Standard", "Estándar"), "Natural", NrL("Cinematic", "Cinematográfico") };
    for (uint32_t i = 0; i < 3; i++)
    {
        if (i > 0)
            ImGui::SameLine();
        if (ImGui::RadioButton(styles[i], std::min(cfg.NvNrStyle.value_or_default(), 2u) == i))
            cfg.NvNrStyle = i;
    }
    bool mask = cfg.NvNrAutoMask.value_or_default();
    if (EvoMesa::Check(NrL("Model's own skin mask", "Máscara de piel del modelo"), &mask))
        cfg.NvNrAutoMask = mask;
    slider(NrL("Detail strength", "Fuerza del detalle"), "##amdTransfer", cfg.NvNrTransfer, 0.0f, 1.0f);
    slider(NrL("Colour strength", "Fuerza del color"), "##amdColour", cfg.NvNrColour, 0.0f, 1.0f);

    if (cfg.NvNrPasses.value_or_default() > 1)
    {
        SectionTitle(NrL("Pass 2", "Pasada 2"));
        slider(NrL("Intensity", "Intensidad"), "##amd2i", cfg.NvNrPass2Intensity, 0.0f, 2.0f);
        slider(NrL("Local structure", "Estructura local"), "##amd2s", cfg.NvNrPass2Structure, 0.0f, 2.0f);
        slider(NrL("Local tone", "Tono local"), "##amd2t", cfg.NvNrPass2Tone, 0.0f, 2.0f);
    }
    if (cfg.NvNrPasses.value_or_default() > 2)
    {
        SectionTitle(NrL("Pass 3", "Pasada 3"));
        slider(NrL("Intensity", "Intensidad"), "##amd3i", cfg.NvNrPass3Intensity, 0.0f, 2.0f);
        slider(NrL("Local structure", "Estructura local"), "##amd3s", cfg.NvNrPass3Structure, 0.0f, 2.0f);
        slider(NrL("Local tone", "Tono local"), "##amd3t", cfg.NvNrPass3Tone, 0.0f, 2.0f);
    }
    WrappedText(kDim, "DLSSNR-AMD, mochizuki0323 (MIT). dlssnr-amd.log");
}

void RenderNeuralRendering()
{
    if (EvoNrAmd::Here())
        return RenderRadeon();
    auto& cfg = *Config::Instance();
    const ImVec4 warn = ImVec4(1.0f, 0.8f, 0.0f, 1.0f);
    const auto st = NrNvBridge::GetStatus();
    const bool active = NrNvBridge::RecentlyActive();

    const auto slider = [](const char* label, const char* id, CustomOptional<float>& option, float low, float high,
                           const char* tip)
    {
        ImGui::TextUnformatted(label);
        if (tip && ImGui::IsItemHovered())
            WrappedTooltip("%s", tip);
        ImGui::SetNextItemWidth(-ImGui::GetFontSize());
        float value = option.value_or_default();
        if (ImGui::SliderFloat(id, &value, low, high, "%.2f", ImGuiSliderFlags_AlwaysClamp))
            option = value;
    };

    // ---- card 0 (left): the switch and what it is doing ----
    {
        SectionTitle("Neural Rendering NVIDIA");
        bool enabled = cfg.NvNrEnabled.value_or_default();
        if (EvoMesa::Check(NrL("Enable Neural Rendering", "Activar Neural Rendering"), &enabled))
            cfg.NvNrEnabled = enabled;

        const bool before = cfg.NvNrBeforeUpscale.value_or_default();
        const char* const places[2] = { NrL("After upscaling (quality)", "Después del escalado (calidad)"),
                                        NrL("Before upscaling (performance)", "Antes del escalado (rendimiento)") };
        ImGui::TextUnformatted(NrL("Apply it", "Aplicarlo"));
        ImGui::SetNextItemWidth(-ImGui::GetFontSize());
        if (ImGui::BeginCombo("##nvPlace", places[before ? 1 : 0]))
        {
            for (int i = 0; i < 2; ++i)
                if (ImGui::Selectable(places[i], (i == 1) == before))
                    cfg.NvNrBeforeUpscale = i == 1;
            ImGui::EndCombo();
        }
        if (before)
            WrappedText(kDim,
                        NrL("With Ray Reconstruction on, or dynamic resolution, it can look worse or flicker.",
                            "Con Ray Reconstruction activado, o resolución dinámica, puede verse peor o parpadear."));

        std::string line;
        ImVec4 colour = kDim;
        if (!enabled)
            line = NrL("Off.", "Desactivado.");
        else
            switch (st.state)
            {
            case NrNv::State::Off:
                line = NrL("Waiting for the game's DLSS, FSR or XeSS frames (DirectX 12).",
                           "Esperando fotogramas de DLSS, FSR o XeSS del juego (DirectX 12).");
                break;
            case NrNv::State::Starting:
                line = NrL("Loading the model...", "Cargando el modelo...");
                break;
            case NrNv::State::Running:
                line = NrL("Processing.", "Procesando.");
                colour = kGood;
                break;
            case NrNv::State::NoDriver:
                line = NrL("The NVIDIA NGX driver is not available.", "El driver NGX de NVIDIA no está disponible.");
                colour = warn;
                break;
            case NrNv::State::BadInputs:
                line = NrL("This game's images can't be used yet.", "Las imágenes de este juego aún no se pueden usar.");
                colour = warn;
                break;
            case NrNv::State::ResourceFailed:
                line = NrL("The textures or the shader could not be created.", "No se pudieron crear las texturas o el shader.");
                colour = warn;
                break;
            case NrNv::State::CreateFailed:
                line = Format(NrL("The model could not be created (0x%08X). Is nvngx_dlssnr.dll next to the game's exe?",
                                  "No se pudo crear el modelo (0x%08X). ¿Está nvngx_dlssnr.dll junto al exe del juego?"), st.code);
                colour = warn;
                break;
            case NrNv::State::EvaluateFailed:
                line = Format(NrL("The model failed (0x%08X). Turn it off and on to retry.",
                                  "El modelo falló (0x%08X). Desactívalo y actívalo para reintentar."), st.code);
                colour = warn;
                break;
            }
        WrappedText(colour, line.c_str());

        if (enabled && st.width)
        {
            ImGui::TextDisabled("%s: %ux%u  (%s %ux%u)", NrL("Model", "Modelo"), st.modelWidth,
                                st.modelHeight, NrL("image", "imagen"), st.width, st.height);
            ImGui::TextDisabled("%s: %u %s %u", NrL("Passes running", "Pases activos"),
                                st.passes, NrL("of", "de"), st.wantedPasses);
            if (st.failedPass)
                WrappedText(warn, Format(NrL("Pass %u failed (0x%08X); the earlier passes still run. Turn NR off and on to retry.",
                                             "El pase %u falló (0x%08X); los anteriores siguen. Apaga y enciende NR para reintentar."),
                                         st.failedPass, st.code).c_str());
            ImGui::TextDisabled("%s: %llu", NrL("Frames processed", "Fotogramas procesados"),
                                (unsigned long long) st.frames);
        }
        if (const int vk = cfg.NvNrToggleKey.value_or_default(); vk > 0)
            WrappedText(kDim,
                        Format(NrL("%s: on/off without opening the menu", "%s: activa o desactiva sin abrir el menú"),
                               KeyName(vk).c_str()).c_str());
    }

    // ---- card 1 (left): how the change is applied, live ----
    {
        SectionTitle(NrL("Picture", "Imagen"));
        bool compare = cfg.NvNrCompare.value_or_default();
        if (EvoMesa::Check(NrL("Split screen comparison", "Comparar a pantalla partida"), &compare))
            cfg.NvNrCompare = compare;
        slider(NrL("Detail strength", "Fuerza del detalle"), "##nvTransfer",
               cfg.NvNrTransfer, 0.0f, 1.5f, nullptr);
        slider(NrL("Colour strength", "Fuerza del color"), "##nvColour", cfg.NvNrColour,
               0.0f, 1.5f, nullptr);
        slider(NrL("Paper white", "Blanco de referencia"), "##nvWhite",
               cfg.NvNrPaperWhite, 0.25f, 4.0f,
               NrL("Raise it if bright areas look wrong.", "Súbelo si las zonas claras se ven mal."));
    }

    // ---- performance ----
    {
        SectionTitle(NrL("Performance", "Rendimiento"));
        const bool before = cfg.NvNrBeforeUpscale.value_or_default();
        ImGui::BeginDisabled(before);
        bool reuse = cfg.NvNrReuse.value_or_default() && !before;
        if (EvoMesa::Check(NrL("Reuse detail between frames", "Reutilizar detalle entre fotogramas"), &reuse))
            cfg.NvNrReuse = reuse;
        ImGui::EndDisabled();
        WrappedText(kDim,
                    NrL("The model runs every other frame. More FPS; with Frame Generation it may flicker. After upscaling only.",
                        "El modelo corre un fotograma sí y otro no. Más FPS; con Frame Generation puede parpadear. Solo después del escalado."));
        if (reuse && st.width)
            ImGui::TextDisabled("%s: %llu", NrL("Reused frames", "Fotogramas reutilizados"), (unsigned long long) st.reused);
    }

    // ---- skin and environment: how much of the edit lands on each ----
    {
        SectionTitle(NrL("Skin and environment", "Piel y entorno"));
        bool protect = cfg.NvNrSkinProtection.value_or_default();
        if (EvoMesa::Check(NrL("Skin protection", "Protección de piel"), &protect))
            cfg.NvNrSkinProtection = protect;
        if (protect)
        {
            const char* const tip = NrL("0 = as the game. 1 = full model effect.", "0 = como el juego. 1 = efecto completo.");
            slider(NrL("Skin: detail and light", "Piel: detalle y luz"),
                   "##nvSkinDetail", cfg.NvNrSkinDetail, 0.0f, 1.0f, tip);
            slider(NrL("Skin: colour", "Piel: color"), "##nvSkinColour", cfg.NvNrSkinColour,
                   0.0f, 1.0f, tip);
            slider(NrL("Environment: detail and light", "Entorno: detalle y luz"), "##nvEnvDetail", cfg.NvNrEnvDetail, 0.0f, 1.0f, tip);
            slider(NrL("Environment: colour", "Entorno: color"), "##nvEnvColour",
                   cfg.NvNrEnvColour, 0.0f, 1.0f, tip);
            bool show = cfg.NvNrShowSkinMask.value_or_default();
            if (EvoMesa::Check(NrL("Show what counts as skin", "Ver qué se considera piel"), &show))
                cfg.NvNrShowSkinMask = show;
        }
    }

    // ---- fixes ----
    {
        SectionTitle(NrL("Fixes", "Correcciones"));
        slider(NrL("Highlight limit", "Límite de brillo"), "##nvRatio",
               cfg.NvNrMaxRatio, 1.0f, 8.0f,
               NrL("The most a pixel may be brightened or darkened.", "Lo máximo que un punto puede aclararse u oscurecerse."));
        const char* const haloTip = NrL("0 is off. It can lighten real shadows too.", "0 es apagado. También puede aclarar sombras reales.");
        slider(NrL("Dark rims near bright objects", "Halos oscuros junto a zonas claras"), "##nvHaloDark", cfg.NvNrHaloDark, 0.0f, 1.0f, haloTip);
        slider(NrL("Dark rims near dark objects", "Halos oscuros junto a zonas oscuras"), "##nvHaloBright", cfg.NvNrHaloBright, 0.0f, 1.0f, haloTip);
        slider(NrL("Halo radius", "Radio del halo"), "##nvHaloRadius",
               cfg.NvNrHaloRadius, 1.0f, 4.0f, nullptr);
    }

    // ---- card 2 (right): the model ----
    {
        SectionTitle(NrL("Model", "Modelo"));
        const float scale = cfg.NvNrModelScale.value_or_default();
        ImGui::TextUnformatted(NrL("Model resolution", "Resolución del modelo"));
        ImGui::SetNextItemWidth(-ImGui::GetFontSize());
        const float scales[] = { 1.0f, 0.75f, 0.67f, 0.5f };
        const std::string preview = Format("%.0f%%", scale * 100.0f);
        if (ImGui::BeginCombo("##nvScale", preview.c_str()))
        {
            for (float option : scales)
                if (ImGui::Selectable(Format("%.0f%%", option * 100.0f).c_str(), std::fabs(scale - option) < 0.005f))
                    cfg.NvNrModelScale = option;
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
            WrappedTooltip("%s", NrL("Lower is faster.", "Menor es más rápido."));

        const bool before = cfg.NvNrBeforeUpscale.value_or_default();
        ImGui::BeginDisabled(before);
        bool stabilize = cfg.NvNrStabilize.value_or_default() && !before;
        if (EvoMesa::Check(NrL("Stabilize with DLSS", "Estabilizar con DLSS"), &stabilize))
            cfg.NvNrStabilize = stabilize;
        ImGui::EndDisabled();
        WrappedText(kDim,
                    NrL("Steadies the model's detail below 100%. Costs a little FPS. After upscaling only.",
                        "Calma el temblor del detalle por debajo del 100%. Cuesta algo de FPS. Solo después del escalado."));
        if (stabilize && active && st.stabilizer == NrNv::StabState::Starting)
            ImGui::TextDisabled("%s", NrL("Preparing...", "Preparando..."));
        else if (stabilize && active && st.stabilizer == NrNv::StabState::Running)
            ImGui::TextDisabled("%s", NrL("Stabilizing", "Estabilizando"));
        else if (stabilize && st.stabilizer == NrNv::StabState::Failed)
            ImGui::TextDisabled("%s (0x%X)", NrL("Could not start; NR continues without it",
                                                "No se pudo iniciar; el NR sigue sin ella"), st.stabilizerCode);
    }

    // ---- card 3 (right): passes, each with its own settings ----
    {
        SectionTitle(NrL("Passes", "Pases"));
        const int passes = static_cast<int>(std::clamp(cfg.NvNrPasses.value_or_default(), 1u, NrNv::kMaxPasses));
        ImGui::TextUnformatted(NrL("Number of passes", "Número de pases"));
        ImGui::SetNextItemWidth(-ImGui::GetFontSize());
        if (ImGui::BeginCombo("##nvPasses", Format("%d", passes).c_str()))
        {
            for (int count = 1; count <= static_cast<int>(NrNv::kMaxPasses); ++count)
                if (ImGui::Selectable(Format("%d", count).c_str(), count == passes))
                    cfg.NvNrPasses = static_cast<uint32_t>(count);
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
            WrappedTooltip("%s", NrL("Each extra pass costs about as much as the first.",
                                     "Cada pase adicional cuesta más o menos lo mismo que el primero."));

        static int selected = 0;
        selected = std::clamp(selected, 0, passes - 1);
        if (passes > 1)
        {
            ImGui::TextUnformatted(NrL("Settings of pass", "Ajustes del pase"));
            for (int pass = 0; pass < passes; ++pass)
            {
                ImGui::SameLine();
                if (ImGui::RadioButton(Format("%d##nvPass", pass + 1).c_str(), selected == pass))
                    selected = pass;
            }
        }

        const auto pick = [](auto& first, auto& second, auto& third) -> auto&
        { return selected == 0 ? first : selected == 1 ? second : third; };
        auto& preset = pick(cfg.NvNrPreset, cfg.NvNrPass2Preset, cfg.NvNrPass3Preset);
        auto& style = pick(cfg.NvNrStyle, cfg.NvNrPass2Style, cfg.NvNrPass3Style);

        const auto combo = [](const char* label, const char* id, CustomOptional<uint32_t>& option,
                              const char* const (&names)[3])
        {
            ImGui::TextUnformatted(label);
            ImGui::SetNextItemWidth(-ImGui::GetFontSize());
            const uint32_t value = std::min(option.value_or_default(), 2u);
            if (ImGui::BeginCombo(id, names[value]))
            {
                for (uint32_t i = 0; i < 3; ++i)
                    if (ImGui::Selectable(names[i], i == value))
                        option = i;
                ImGui::EndCombo();
            }
        };
        const char* const models[3] = { NrL("Automatic", "Automático"), "FP8 Original",
                                        "FP8 Optimized" };
        const char* const styles[3] = { NrL("Standard", "Estándar"),
                                        NrL("Natural", "Natural"),
                                        NrL("Cinematic", "Cinematográfico") };
        combo(NrL("Model", "Modelo"), "##nvPreset", preset, models);
        combo(NrL("Style", "Estilo"), "##nvStyle", style, styles);
        slider(NrL("Intensity", "Intensidad"), "##nvIntensity",
               pick(cfg.NvNrIntensity, cfg.NvNrPass2Intensity, cfg.NvNrPass3Intensity), 0.0f, 2.0f, nullptr);
        slider(NrL("Local structure", "Estructura local"), "##nvStructure",
               pick(cfg.NvNrStructure, cfg.NvNrPass2Structure, cfg.NvNrPass3Structure), 0.0f, 2.0f, nullptr);
        slider(NrL("Local tone", "Tono local"), "##nvTone",
               pick(cfg.NvNrTone, cfg.NvNrPass2Tone, cfg.NvNrPass3Tone), 0.0f, 2.0f, nullptr);
        slider(NrL("Skin structure", "Estructura de piel"), "##nvSkin",
               pick(cfg.NvNrSkin, cfg.NvNrPass2Skin, cfg.NvNrPass3Skin), -1.0f, 2.0f,
               NrL("-1 is the default.", "-1 es el valor por defecto."));
        auto& autoMask = pick(cfg.NvNrAutoMask, cfg.NvNrPass2AutoMask, cfg.NvNrPass3AutoMask);
        bool mask = autoMask.value_or_default();
        if (EvoMesa::Check(NrL("Model's own skin mask", "Máscara de piel del modelo"), &mask))
            autoMask = mask;
    }
}
} // namespace EvoPanel
