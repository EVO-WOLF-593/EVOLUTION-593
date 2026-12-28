#include "pch.h"
#include "ReShadePresets.h"
#include "ReShadePreset.h"

#include <Util.h>
#include <misc/IlionReShade.h>
#include <misc/IlionReShadeCatalog.h>

#include <shlobj.h>

#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

namespace RenReShadePresets
{
namespace
{
constexpr uintmax_t kMaxPreset = 4u << 20;

// Only the render thread (the menu and Tick) touches these
fs::path current;
std::vector<Effect> effects;
ULONGLONG lookedAt = 0;

enum class Job
{
    None,
    Index,    // waiting for the package list
    Effects,  // installing one after another
};
Job job = Job::None;
std::vector<std::string> queue;
std::string downloading;
bool catalogueFailed = false;

fs::path Game() { return Util::ExePath().parent_path(); }
fs::path Folder() { return Game() / L"reshade-presets"; }
fs::path Originals() { return Folder() / L"originales"; }

bool Read(const fs::path& path, std::string& out)
{
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec || size == 0 || size > kMaxPreset)
        return false;

    std::ifstream in(path, std::ios::binary);
    out.assign((size_t) size, '\0');
    return in && in.read(out.data(), (std::streamsize) size).good();
}

bool Write(const fs::path& path, const std::string& data)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    return out.write(data.data(), (std::streamsize) data.size()).good();
}

bool IsIni(const fs::path& path) { return RenReShadePreset::Lower(Utf8(path.extension())) == ".ini"; }

// Every .fx under the shaders folder, lower-case names
std::vector<std::string> ShaderFiles()
{
    std::vector<std::string> names;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(Game() / L"reshade-shaders", ec), end; !ec && it != end; it.increment(ec))
        if (RenReShadePreset::Lower(Utf8(it->path().extension())) == ".fx")
            names.push_back(RenReShadePreset::Lower(Utf8(it->path().filename())));
    return names;
}

void Look()
{
    lookedAt = GetTickCount64();

    std::string content;
    std::vector<std::string> names;
    std::error_code ec;
    const fs::path original = Originals() / current.filename();

    if (current.empty() || !Read(fs::exists(original, ec) ? original : current, content) ||
        !RenReShadePreset::Parse(content, names))
    {
        effects.clear();
        return;
    }

    const auto files = ShaderFiles();
    std::vector<Effect> found;

    for (const auto& name : names)
    {
        Effect effect { name };
        effect.onDisk = std::find(files.begin(), files.end(), RenReShadePreset::Lower(name)) != files.end();

        if (!effect.onDisk)
        {
            const auto state = IlionReShadeCatalog::StateOf(name);
            if (state.kind == IlionReShadeCatalog::EffectState::Failed)
                effect.error = state.message + (state.detail.empty() ? "" : " (" + state.detail + ")");
        }

        for (const auto& old : effects)
            if (old.file == name)
                effect.notInCatalogue = old.notInCatalogue && !effect.onDisk;

        found.push_back(effect);
    }

    effects = std::move(found);
}

// ReShade rewrites a preset without the effects it didn't have. When the copy lost some, the original comes back
void Restore()
{
    std::string original, copy;
    std::vector<std::string> names;

    if (!Read(Originals() / current.filename(), original) || !RenReShadePreset::Parse(original, names))
        return;

    bool lost = !Read(current, copy);
    const std::string low = RenReShadePreset::Lower(copy);
    for (const auto& name : names)
        lost = lost || low.find(RenReShadePreset::Lower(name)) == std::string::npos;

    if (lost)
        Write(current, original);
}

void Apply()
{
    Restore();
    IlionReShade::SetPreset(Utf8(current));
}

// Starts the downloads; Tick() carries them out
void StartDownloads()
{
    catalogueFailed = false;
    job = Job::Index;

    if (IlionReShadeCatalog::Get().index != IlionReShadeCatalog::Snapshot::Ready)
        IlionReShadeCatalog::LoadIndex();
}

// Effects on disk: ReShade gets the preset at once. Otherwise they are downloaded first
void Select()
{
    catalogueFailed = false;
    effects.clear();
    Look();

    job = Job::None;
    queue.clear();

    if (std::any_of(effects.begin(), effects.end(), [](const Effect& e) { return !e.onDisk; }))
        StartDownloads();
    else
        Apply();
}

// The package of the catalogue that has the effect
bool Find(const IlionReShadeCatalog::Snapshot& catalogue, const std::string& file, size_t& package, std::string& exact)
{
    for (size_t p = 0; p < catalogue.packages.size(); ++p)
        for (const auto& effect : catalogue.packages[p].effects)
            if (RenReShadePreset::Lower(effect) == RenReShadePreset::Lower(file))
            {
                package = p;
                exact = effect;
                return true;
            }

    return false;
}

// The downloads ended: ReShade may have rewritten the preset without the effects it didn't have yet
void Finish()
{
    job = Job::None;
    downloading.clear();
    IlionReShade::ReloadEffect("");
    Apply();
    Look();
}
} // namespace

std::string Utf8(const fs::path& path)
{
    const auto text = path.u8string();
    return { reinterpret_cast<const char*>(text.data()), text.size() };
}

std::vector<Place> Places()
{
    std::vector<Place> places;

    const std::pair<const char*, const KNOWNFOLDERID*> known[] = { { "downloads", &FOLDERID_Downloads },
                                                                   { "desktop", &FOLDERID_Desktop },
                                                                   { "documents", &FOLDERID_Documents } };
    for (const auto& [key, id] : known)
    {
        PWSTR path = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(*id, 0, nullptr, &path)))
            places.push_back({ key, path });
        CoTaskMemFree(path);
    }

    places.push_back({ "game", Game() });

    static const char* const drives[26] = { "A:", "B:", "C:", "D:", "E:", "F:", "G:", "H:", "I:",
                                            "J:", "K:", "L:", "M:", "N:", "O:", "P:", "Q:", "R:",
                                            "S:", "T:", "U:", "V:", "W:", "X:", "Y:", "Z:" };
    const DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i)
        if (mask & (1u << i))
            places.push_back({ drives[i], fs::path(std::string(drives[i]) + "\\") });

    return places;
}

std::vector<Entry> List(const fs::path& folder)
{
    std::vector<Entry> list;
    std::error_code ec;

    for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end && list.size() < 2000; it.increment(ec))
    {
        std::error_code type;
        const bool isFolder = it->is_directory(type);

        if (type || (!isFolder && !IsIni(it->path())))
            continue;

        list.push_back({ it->path(), Utf8(it->path().filename()), isFolder });
    }

    std::sort(list.begin(), list.end(),
              [](const Entry& a, const Entry& b)
              {
                  return a.folder != b.folder ? a.folder
                                              : RenReShadePreset::Lower(a.name) < RenReShadePreset::Lower(b.name);
              });
    return list;
}

std::vector<Entry> Saved()
{
    auto list = List(Folder());
    std::erase_if(list, [](const Entry& e) { return e.folder; });
    return list;
}

Result Import(const fs::path& source)
{
    std::string content;
    std::vector<std::string> names;

    if (!Read(source, content))
        return Result::Unreadable;
    if (!RenReShadePreset::Parse(content, names))
        return Result::NotAPreset;

    std::error_code ec;
    fs::create_directories(Originals(), ec);

    // A different preset with the same name keeps its own; the same one is taken again as it was
    fs::path target;
    for (int number = 1; number < 100; ++number)
    {
        fs::path name = source.stem();
        if (number > 1)
            name += L" " + std::to_wstring(number);
        name += L".ini";

        std::string kept;
        target = Folder() / name;

        if (!fs::exists(target, ec) || (Read(Originals() / name, kept) && kept == content))
            break;
    }

    if (!Write(Originals() / target.filename(), content) || !Write(target, content))
        return Result::Write;

    current = target;
    Select();
    return Result::Ok;
}

Result Use(const fs::path& saved)
{
    std::error_code ec;
    if (!fs::exists(saved, ec))
        return Result::Unreadable;

    current = saved;
    Select();
    return Result::Ok;
}

bool Remove(const fs::path& saved, const std::string& reshadeIsUsing)
{
    if (!IsIni(saved))
        return false;

    const fs::path copy = Folder() / saved.filename();
    const fs::path used(std::u8string(reshadeIsUsing.begin(), reshadeIsUsing.end()));
    std::error_code ec;
    const bool inUse = (!current.empty() && current.filename() == copy.filename()) ||
                       (!used.empty() && fs::equivalent(used, copy, ec));

    if (inUse)
    {
        job = Job::None;
        queue.clear();
        downloading.clear();
        current.clear();
        effects.clear();

        const fs::path standard = Game() / L"ReShadePreset.ini";
        if (!fs::exists(standard, ec))
            Write(standard, "Techniques=\r\n");
        IlionReShade::SetPreset(Utf8(standard));
    }

    fs::remove(Originals() / copy.filename(), ec);
    return fs::remove(copy, ec);
}

void Adopt(const std::string& path)
{
    if (!current.empty() || path.empty())
        return;

    const fs::path file(std::u8string(path.begin(), path.end()));
    std::error_code ec;
    if (fs::equivalent(file.parent_path(), Folder(), ec))
    {
        current = Folder() / file.filename();
        Look();
    }
}

fs::path Current() { return current; }

std::vector<Effect> CurrentEffects()
{
    if (GetTickCount64() - lookedAt > 1000)
        Look();
    return effects;
}

void DownloadMissing()
{
    if (job == Job::None && !current.empty())
        StartDownloads();
}

bool Downloading() { return job != Job::None; }

std::string DownloadingName() { return job == Job::Effects ? downloading : std::string(); }

bool CatalogueFailed() { return catalogueFailed; }

void Tick()
{
    if (job == Job::None)
        return;

    const auto catalogue = IlionReShadeCatalog::Get();
    using Index = IlionReShadeCatalog::Snapshot;

    if (job == Job::Index)
    {
        if (catalogue.index == Index::Loading || catalogue.busy)
            return;

        if (catalogue.index != Index::Ready)
        {
            catalogueFailed = true;
            job = Job::None;
            Apply(); // with what there is
            return;
        }

        Look();
        queue.clear();
        for (auto& effect : effects)
        {
            size_t package = 0;
            std::string exact;
            if (effect.onDisk)
                continue;
            if (Find(catalogue, effect.file, package, exact))
                queue.push_back(effect.file);
            else
                effect.notInCatalogue = true;
        }
        job = Job::Effects;
        return;
    }

    if (catalogue.busy)
        return;

    if (queue.empty())
        return Finish();

    size_t package = 0;
    std::string exact;
    if (!Find(catalogue, queue.back(), package, exact))
        queue.pop_back();
    else if (IlionReShadeCatalog::Install(package, exact))
    {
        downloading = exact;
        queue.pop_back();
    }
}
} // namespace RenReShadePresets
