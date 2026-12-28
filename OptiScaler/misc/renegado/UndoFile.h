#pragma once
// optiscaler-renegado: the few settings of before the last change, as key=value lines
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

namespace RenUndo
{
using Values = std::map<std::string, std::string>;

inline bool Write(const std::filesystem::path& file, const Values& values)
{
    std::ofstream out(file, std::ios::trunc);
    out << "; EVOLUTION-593: ajustes de antes del ultimo cambio de Soluciones\n";
    for (const auto& [key, value] : values)
        out << key << '=' << value << '\n';
    out.flush();
    return out.good();
}

inline Values Read(const std::filesystem::path& file)
{
    Values values;
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);)
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const auto at = line.find('=');
        if (line.empty() || line.front() == ';' || at == std::string::npos)
            continue;
        values[line.substr(0, at)] = line.substr(at + 1);
    }
    return values;
}
} // namespace RenUndo
