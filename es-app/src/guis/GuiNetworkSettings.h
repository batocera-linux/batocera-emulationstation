#pragma once

#include "GuiSettings.h"
#include <vector>
#include <cstring>

class Window;

class GuiNetworkSettings : public GuiSettings
{
public:
	GuiNetworkSettings(Window* window, bool selectWifiEnable = false);

private:
	void openWifiNetworks(int cursorIndex = 0);
	void openWifiNetwork(const std::string& slot, const std::function<void()>& onClose);

	static std::vector<std::pair<std::string, std::string>> getCountryCodes();
	static void openWifiSettings(Window* win, const std::string& title, const std::string& data, const std::function<void(std::string)>& onsave);
	static std::string getOtherWifiNetworksState();
};
