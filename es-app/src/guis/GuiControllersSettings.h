#pragma once

#include "GuiSettings.h"
#include <vector>

class Window;

class InputConfigInfo
{
public:
	InputConfigInfo(const std::string& ideviceName, const std::string& ideviceGUIDString, const std::string& idevicePath)
	{
		name = ideviceName;
		guid = ideviceGUIDString;
		path = idevicePath;
	}

	std::string name;
	std::string guid;
	std::string path;
};

class GuiControllersSettings : public GuiSettings
{
public:
	static std::string getControllersSettingsLabel();
	static void openControllersSettings(Window* wnd, int autoSel = 0);
	
	GuiControllersSettings(Window* wnd, int autosel = 0);
	~GuiControllersSettings();

private:
	void openControllersSpecificSettings_sindengun();
	void openControllersSpecificSettings_wiigun();
	void openControllersSpecificSettings_steamdeckgun();
	void openControllersHotkeys();
  	void openGlobalHotkeys();
  	void openKeyboardtopads();
  	void openLightguns();
    	void openTrackballSpinners();
	void openGyroCalibration();
  	void openLEDBatteryLevels();
  	void initializeGlobalHotkeys(Window* window, GuiSettings* s);
  	void declareGlobalHotkey(Window* window, GuiSettings* s);
  	void initializeTrackballSpinners(Window* window, GuiSettings* s);
  	void declareTrackballSpinners(Window* window, GuiSettings* s, const std::string& type);

	std::vector<InputConfigInfo*> mLoadedInput;
	void clearLoadedInput();
};
