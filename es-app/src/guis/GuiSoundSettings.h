#pragma once

#include "GuiSettings.h"

class Window;
class MusicService;

class GuiSoundSettings : public GuiSettings
{
public:
	GuiSoundSettings(Window* window, int selectDefault = 0);

private:	
	static void openMusicServiceSettings(Window* window, MusicService* service);
};
