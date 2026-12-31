#include "pch.h"
#include "EvoPanel.h"

#include <Config.h>

namespace EvoPanel
{
void ToggleSmoother()
{
    auto& enabled = Config::Instance()->EvoSmoothEnabled;
    enabled = !enabled.value_or_default();
}
} // namespace EvoPanel
