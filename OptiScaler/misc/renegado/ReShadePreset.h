#pragma once

// optiscaler-renegado: ReShade preset files (.ini). Portable, so it can be tested on its own.

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace RenReShadePreset
{
inline std::string Trim(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

inline std::string Lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char) std::tolower(c); });
    return s;
}

// The effect files a preset switches on: the "Techniques=Name@File.fx,..." line before the first [section].
// False when the file has no such line: it isn't a ReShade preset (ReShade.ini and other .ini files)
inline bool Parse(const std::string& content, std::vector<std::string>& effects)
{
    effects.clear();
    size_t at = content.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;

    while (at < content.size())
    {
        size_t end = content.find('\n', at);
        if (end == std::string::npos)
            end = content.size();
        const std::string line = Trim(content.substr(at, end - at));
        at = end + 1;

        if (!line.empty() && line[0] == '[')
            return false;

        const size_t equals = line.find('=');
        if (equals == std::string::npos || Lower(Trim(line.substr(0, equals))) != "techniques")
            continue;

        const std::string list = line.substr(equals + 1);
        for (size_t from = 0; from <= list.size();)
        {
            size_t comma = list.find(',', from);
            if (comma == std::string::npos)
                comma = list.size();
            const std::string entry = Trim(list.substr(from, comma - from));
            from = comma + 1;

            const size_t sign = entry.find('@');
            if (sign == std::string::npos)
                continue;
            const std::string file = Trim(entry.substr(sign + 1));

            // A name only: never a path
            if (file.empty() || file.find_first_of("/\\:") != std::string::npos)
                continue;
            if (std::none_of(effects.begin(), effects.end(),
                             [&](const std::string& e) { return Lower(e) == Lower(file); }))
                effects.push_back(file);
        }

        return true;
    }

    return false;
}
} // namespace RenReShadePreset
