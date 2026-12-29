#pragma once

#include "guis/GuiSettings.h"

class GuiMenu;

class GuiUpdatesSettings : public GuiSettings
{
public:
	GuiUpdatesSettings(Window* window, bool selectTorrentService = false);

private:
	void addDownloadOptions();
	void addSoftwareUpdateOptions();
	void addTorrentOptions(bool selectTorrentService);
};
