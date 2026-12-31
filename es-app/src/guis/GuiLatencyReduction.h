#pragma once

#include <string>
#include <utility>
#include <vector>

#include "GuiSettings.h"

class GuiLatencyReduction : public GuiSettings
{
public:
	GuiLatencyReduction(Window* window, const std::string& configName);

private:
	std::string mConfigName;
};
