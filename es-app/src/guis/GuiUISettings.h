#pragma once

#include "guis/GuiSettings.h"

class GuiMenu;
class SystemData;

class GuiUISettings : public GuiSettings
{
public:
	GuiUISettings(Window* window, GuiMenu* parentMenu);

	virtual std::vector<HelpPrompt> getHelpPrompts() override;

private:
	void loadActivePage();

	void addAppearanceOptions();
	void addThemeSetOption(SystemData* system);
	void addGamelistViewStyleOption(SystemData* system);
	void addDisplayOptions();
	void addGamelistOptions();
	void addIconOptions();
	void applyChanges();

	void loadSubsetSettings(const std::string& themeName);
	void saveSubsetSettings();

	void openScreensaverOptions();	

	// Ne pas nommer ce membre "mMenu" : GuiSettings en a déjà un.
	GuiMenu* mParentMenu;
};
