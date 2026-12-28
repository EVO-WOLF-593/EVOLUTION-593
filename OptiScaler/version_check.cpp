#include "pch.h"

#include "version_check.h"

#include "resource.h"

#include <format>

const std::string& VersionCheck::CurrentVersionString()
{
    static const std::string version =
        std::format("{}.{}.{}", VER_MAJOR_VERSION, VER_MINOR_VERSION, VER_HOTFIX_VERSION);
    return version;
}
