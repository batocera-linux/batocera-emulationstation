#pragma once

#include "guis/GuiSettings.h"

class GuiMenu;

class GuiDeveloperSettings : public GuiSettings
{
public:
	GuiDeveloperSettings(Window* window);

private:
	void openFormatDriveSettings();

	void addVideoOptions();
	void addTools();
	void addDisplaySettings();
	void addDataManagement();
	void addUserInterfaceOptions();
	void addOptimizations();
	void applyChanges();
};
