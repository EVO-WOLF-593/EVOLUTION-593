#include "pch.h"
#include "EvoReShade.h"

#include <SysUtils.h>

#include "../external/reshade/include/reshade.hpp"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <optional>

namespace api = reshade::api;
namespace fs = std::filesystem;

namespace EvoReShade
{
namespace
{
constexpr ULONGLONG kRetry = 2000;   // looking for ReShade again
constexpr ULONGLONG kLooking = 1000; // without a Get() the menu is closed
constexpr ULONGLONG kRefresh = 200;
constexpr ULONGLONG kSave = 700; // after the last change, a slider sends one per frame
constexpr ULONGLONG kFlush = 1600; // ReShade's own delay to write a preset, and some more
constexpr ULONGLONG kGone = 1000; // a runtime that doesn't present any more

struct Command
{
    std::string key; // a newer one with the same key takes its place
    std::function<void(api::effect_runtime*)> run;
    bool save = false; // the preset has to be written afterwards
};

std::mutex mutex; // never held while ReShade is called
Snapshot copy;
std::vector<Command> commands;
std::string watched;

std::atomic<bool> attached { false };
std::atomic<bool> refused { false };
std::atomic<ULONGLONG> lookedAt { 0 };
ULONGLONG triedAt = 0;

// Only in ReShade's callbacks. With the generator there can be two swapchains, and a runtime for each
std::atomic<api::effect_runtime*> runtime { nullptr };
std::atomic<ULONGLONG> presentedAt { 0 };
ULONGLONG refreshedAt = 0, changedAt = 0;
bool loaded = true; // false while its effects are being compiled: a preset saved then would lose them

// The one this code is in: ReShade tells its add-ons apart by it
HMODULE Self()
{
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR) &Self,
                       &self);
    return self;
}

// Its functions give a text's size first, with the final zero, and then the text
template <typename F> std::string Text(F&& ask)
{
    size_t size = 0;
    ask(nullptr, &size);
    if (size == 0)
        return {};

    std::string text(size, '\0');
    ask(text.data(), &size);
    text.resize(std::min(size, text.size()));
    while (!text.empty() && text.back() == '\0')
        text.pop_back();
    return text;
}

std::string Note(api::effect_runtime* rt, api::effect_technique t, const char* name)
{
    return Text([&](char* out, size_t* size) { rt->get_annotation_string_from_technique(t, name, out, size); });
}

std::string Note(api::effect_runtime* rt, api::effect_uniform_variable v, const char* name)
{
    return Text([&](char* out, size_t* size) { rt->get_annotation_string_from_uniform_variable(v, name, out, size); });
}

double Number(api::effect_runtime* rt, api::effect_uniform_variable v, const char* name, double otherwise)
{
    float value = 0;
    return rt->get_annotation_float_from_uniform_variable(v, name, &value, 1) ? value : otherwise;
}

template <typename H> struct Found
{
    std::vector<H> handles;
    static void Add(api::effect_runtime*, H handle, void* data) { ((Found*) data)->handles.push_back(handle); }
};

std::vector<Technique> ReadTechniques(api::effect_runtime* rt)
{
    Found<api::effect_technique> found;
    rt->enumerate_techniques(nullptr, &Found<api::effect_technique>::Add, &found);

    std::vector<Technique> list;
    for (const auto t : found.handles)
    {
        bool hidden = false;
        if (rt->get_annotation_bool_from_technique(t, "hidden", &hidden, 1) && hidden)
            continue;

        Technique one;
        one.name = Text([&](char* out, size_t* size) { rt->get_technique_name(t, out, size); });
        one.file = Text([&](char* out, size_t* size) { rt->get_technique_effect_name(t, out, size); });
        one.label = Note(rt, t, "ui_label");
        one.tooltip = Note(rt, t, "ui_tooltip");
        one.on = rt->get_technique_state(t);
        if (one.label.empty())
            one.label = one.name;
        list.push_back(std::move(one));
    }
    return list;
}

// What ReShade gives a value itself (time, mouse, depth...) isn't a setting, nor are arrays and matrices shown
std::optional<Setting> ReadSetting(api::effect_runtime* rt, api::effect_uniform_variable v)
{
    api::format type {};
    uint32_t rows = 0, columns = 0, length = 0;
    rt->get_uniform_variable_type(v, &type, &rows, &columns, &length);

    bool hidden = false;
    rt->get_annotation_bool_from_uniform_variable(v, "hidden", &hidden, 1);
    if (hidden || columns > 1 || length > 1 || rows > 4 || !Note(rt, v, "source").empty())
        return {};

    Setting s;
    s.count = std::max(rows, 1u);
    s.name = Text([&](char* out, size_t* size) { rt->get_uniform_variable_name(v, out, size); });
    s.label = Note(rt, v, "ui_label");
    s.tooltip = Note(rt, v, "ui_tooltip");
    s.category = Note(rt, v, "ui_category");
    if (s.label.empty())
        s.label = s.name;

    const auto take = [&](auto& values)
    {
        for (uint32_t i = 0; i < s.count; ++i)
            s.value[i] = (double) values[i];
    };

    if (type == api::format::r32_typeless)
    {
        bool values[4] {};
        rt->get_uniform_value_bool(v, values, s.count);
        s.kind = Setting::Kind::Bool;
        take(values);
    }
    else if (type == api::format::r32_sint)
    {
        int32_t values[4] {};
        rt->get_uniform_value_int(v, values, s.count);
        s.kind = Setting::Kind::Int;
        take(values);
    }
    else if (type == api::format::r32_uint)
    {
        uint32_t values[4] {};
        rt->get_uniform_value_uint(v, values, s.count);
        s.kind = Setting::Kind::Uint;
        take(values);
    }
    else
    {
        float values[4] {};
        rt->get_uniform_value_float(v, values, s.count);
        take(values);
    }

    const std::string widget = Note(rt, v, "ui_type");
    if (widget == "slider")
        s.widget = Setting::Widget::Slider;
    else if (widget == "color" && s.kind == Setting::Kind::Float && s.count >= 3)
        s.widget = Setting::Widget::Color;
    else if (widget == "combo" || widget == "list" || widget == "radio")
        s.widget = Setting::Widget::Combo;

    s.low = Number(rt, v, "ui_min", 0);
    s.high = Number(rt, v, "ui_max", 0);
    s.step = Number(rt, v, "ui_step", 0);

    // One after another, each with its final zero
    if (s.widget == Setting::Widget::Combo)
    {
        const std::string items = Note(rt, v, "ui_items");
        for (size_t at = 0; at < items.size();)
        {
            const size_t end = std::min(items.find('\0', at), items.size());
            if (end > at)
                s.items.push_back(items.substr(at, end - at));
            at = end + 1;
        }
        if (s.items.empty() || s.count > 1)
            s.widget = Setting::Widget::Drag;
    }
    return s;
}

std::vector<Setting> ReadSettings(api::effect_runtime* rt, const std::string& file)
{
    std::vector<Setting> list;
    if (file.empty())
        return list;

    Found<api::effect_uniform_variable> found;
    rt->enumerate_uniform_variables(file.c_str(), &Found<api::effect_uniform_variable>::Add, &found);
    for (const auto v : found.handles)
        if (auto s = ReadSetting(rt, v))
            list.push_back(std::move(*s));
    return list;
}

std::string PresetOf(api::effect_runtime* rt)
{
    return Text([&](char* out, size_t* size) { rt->get_current_preset_path(out, size); });
}

fs::path Path(const std::string& utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }

std::string Utf8(const fs::path& path)
{
    const auto text = path.u8string();
    return { reinterpret_cast<const char*>(text.data()), text.size() };
}

bool WriteAll(const fs::path& path, const std::string& data)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    return out.write(data.data(), (std::streamsize) data.size()).good();
}

// ReShade saves the preset it leaves before reading the new one, and it writes to disk about a second later. When both are the
// same file, that would lose what was just written in it: ReShade waits in an empty one until it has written, and then the
// file is put back as it was
struct
{
    std::string path, content;
    ULONGLONG at = 0; // 0: nothing waiting
} comeBack;

void PutBack()
{
    std::error_code ec;
    WriteAll(Path(comeBack.path), comeBack.content);
    fs::last_write_time(Path(comeBack.path), fs::file_time_type::clock::now() + std::chrono::seconds(1), ec);
    comeBack.at = 0;
}

void ChangePreset(api::effect_runtime* rt, const std::string& path)
{
    std::error_code ec;
    if (comeBack.at != 0)
    {
        if (fs::equivalent(Path(comeBack.path), Path(path), ec))
            return;
        PutBack();
    }

    if (!fs::equivalent(Path(PresetOf(rt)), Path(path), ec))
        return rt->set_current_preset_path(path.c_str());

    std::string content;
    {
        std::ifstream in(Path(path), std::ios::binary);
        content.assign(std::istreambuf_iterator<char>(in), {});
    }

    const fs::path empty = fs::temp_directory_path(ec) / L"evolution-593-reshade.ini";
    if (content.empty() || ec || !WriteAll(empty, "Techniques=\r\n"))
        return;

    rt->set_current_preset_path(Utf8(empty).c_str());
    comeBack = { path, std::move(content), GetTickCount64() + kFlush };
}

void OnPresent(api::effect_runtime* rt)
{
    const ULONGLONG now = GetTickCount64();

    if (runtime != rt)
    {
        if (runtime != nullptr && now - presentedAt < kGone)
            return;
        LOG_INFO("ReShade draws on window {:X}", (size_t) rt->get_hwnd());
        runtime = rt;
        refreshedAt = 0;
    }
    presentedAt = now;

    std::vector<Command> todo;
    std::string file;
    {
        std::lock_guard lock(mutex);
        todo.swap(commands);
        file = watched;
    }

    for (const auto& command : todo)
    {
        command.run(rt);
        if (command.save)
            changedAt = now;
    }

    if (comeBack.at != 0 && now > comeBack.at)
    {
        PutBack();
        rt->set_current_preset_path(comeBack.path.c_str());
        changedAt = 0;
    }

    if (changedAt != 0 && loaded && now - changedAt > kSave)
    {
        changedAt = 0;
        if (!ReadTechniques(rt).empty())
            rt->save_current_preset();
    }

    const bool looking = now - lookedAt < kLooking;
    if (todo.empty() && (!looking || now - refreshedAt < kRefresh))
        return;
    refreshedAt = now;

    Snapshot fresh;
    fresh.status = Status::Ready;
    fresh.on = rt->get_effects_state();
    fresh.preset = PresetOf(rt);
    fresh.techniques = ReadTechniques(rt);
    fresh.watched = file;
    fresh.settings = ReadSettings(rt, file);

    std::lock_guard lock(mutex);
    if (commands.empty()) // otherwise what the menu shows is newer
        copy = std::move(fresh);
}

void OnDestroy(api::effect_runtime* rt)
{
    if (runtime != rt)
        return;
    changedAt = 0; // its effects are gone already, nothing can be saved
    loaded = false;
    if (comeBack.at != 0) // its settings remember the preset in use
        rt->set_current_preset_path(comeBack.path.c_str());
    runtime = nullptr;

    std::lock_guard lock(mutex);
    copy.status = Status::Waiting;
}

void OnReloaded(api::effect_runtime* rt)
{
    if (runtime == nullptr || runtime == rt)
        loaded = true;
}

void Send(Command command)
{
    std::lock_guard lock(mutex);
    std::erase_if(commands, [&](const Command& c) { return c.key == command.key; });
    commands.push_back(std::move(command));
}

template <typename F> void EachUniform(api::effect_runtime* rt, const std::string& file, F&& f)
{
    Found<api::effect_uniform_variable> found;
    rt->enumerate_uniform_variables(file.c_str(), &Found<api::effect_uniform_variable>::Add, &found);
    for (const auto v : found.handles)
        f(v);
}
} // namespace

void Attach()
{
    if (attached || refused)
        return;

    std::lock_guard lock(mutex);
    const ULONGLONG now = GetTickCount64();
    if (attached || refused || (triedAt != 0 && now - triedAt < kRetry))
        return;
    triedAt = now;

    // The game may have a ReShade that isn't loaded by us
    const HMODULE module = reshade::internal::get_reshade_module_handle();
    if (module == nullptr)
    {
        copy.status = reshadeModule != nullptr ? Status::NoAddons : Status::Absent;
        return;
    }

    if (!reshade::register_addon(Self(), module))
    {
        LOG_ERROR("ReShade doesn't take add-ons, or not of this API version");
        copy.status = Status::NoAddons;
        refused = true;
        return;
    }

    reshade::register_event<reshade::addon_event::reshade_present>(&OnPresent);
    reshade::register_event<reshade::addon_event::destroy_effect_runtime>(&OnDestroy);
    reshade::register_event<reshade::addon_event::reshade_reloaded_effects>(&OnReloaded);
    copy.status = Status::Waiting;
    attached = true;
    LOG_INFO("Registered with ReShade");
}

void Shutdown()
{
    if (!attached.exchange(false))
        return;
    reshade::unregister_event<reshade::addon_event::reshade_present>(&OnPresent);
    reshade::unregister_event<reshade::addon_event::destroy_effect_runtime>(&OnDestroy);
    reshade::unregister_event<reshade::addon_event::reshade_reloaded_effects>(&OnReloaded);
    reshade::unregister_addon(Self());
}

Snapshot Get()
{
    Attach();
    lookedAt = GetTickCount64();
    std::lock_guard lock(mutex);
    return copy;
}

void Watch(const std::string& file)
{
    std::lock_guard lock(mutex);
    if (watched != file)
    {
        watched = file;
        copy.watched = file;
        copy.settings.clear();
    }
}

void SetOn(bool on)
{
    Send({ "on", [on](api::effect_runtime* rt) { rt->set_effects_state(on); } });
    std::lock_guard lock(mutex);
    copy.on = on;
}

void SetTechnique(const std::string& file, const std::string& name, bool on)
{
    Send({ "t|" + file + "|" + name,
           [=](api::effect_runtime* rt)
           {
               if (const auto t = rt->find_technique(file.c_str(), name.c_str()); t != 0)
                   rt->set_technique_state(t, on);
           },
           true });

    std::lock_guard lock(mutex);
    for (auto& t : copy.techniques)
        if (t.file == file && t.name == name)
            t.on = on;
}

void SetSetting(const std::string& file, const Setting& s)
{
    Send({ "u|" + file + "|" + s.name,
           [file, name = s.name, kind = s.kind, count = std::min(s.count, 4u), value = s.value](api::effect_runtime* rt)
           {
               const auto v = rt->find_uniform_variable(file.c_str(), name.c_str());
               if (v == 0)
                   return;

               bool b[4] {};
               int32_t n[4] {};
               uint32_t u[4] {};
               float f[4] {};
               for (uint32_t i = 0; i < count; ++i)
               {
                   b[i] = value[i] != 0;
                   n[i] = (int32_t) value[i];
                   u[i] = (uint32_t) std::max(value[i], 0.0);
                   f[i] = (float) value[i];
               }

               if (kind == Setting::Kind::Bool)
                   rt->set_uniform_value_bool(v, b, count);
               else if (kind == Setting::Kind::Int)
                   rt->set_uniform_value_int(v, n, count);
               else if (kind == Setting::Kind::Uint)
                   rt->set_uniform_value_uint(v, u, count);
               else
                   rt->set_uniform_value_float(v, f, count);
           },
           true });

    std::lock_guard lock(mutex);
    if (copy.watched == file)
        for (auto& mine : copy.settings)
            if (mine.name == s.name)
                mine.value = s.value;
}

void ResetSettings(const std::string& file)
{
    Send({ "r|" + file,
           [file](api::effect_runtime* rt)
           {
               EachUniform(rt, file,
                           [&](api::effect_uniform_variable v)
                           {
                               if (Note(rt, v, "source").empty())
                                   rt->reset_uniform_value(v);
                           });
           },
           true });
}

void SetPreset(const std::string& path)
{
    Send({ "preset", [path](api::effect_runtime* rt) { ChangePreset(rt, path); } });
}

void Reload(const std::string& file)
{
    Send({ "reload|" + file, [file](api::effect_runtime* rt)
           { rt->reload_effect_next_frame(file.empty() ? nullptr : file.c_str()); } });
}
} // namespace EvoReShade
