#pragma once

#include <memory>
#include <string>

#include "guis/GuiSettings.h"

template<typename T> class OptionListComponent;

class GuiFormatDriveSettings : public GuiSettings
{
public:
	GuiFormatDriveSettings(Window* window);

private:
	void addDriveOption();
	void addFileSystemOption();
	void formatNow();

	std::shared_ptr<OptionListComponent<std::string>> mDrives;
	std::shared_ptr<OptionListComponent<std::string>> mFileSystems;
};
