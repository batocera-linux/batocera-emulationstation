#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>

#include "guis/GuiSettings.h"

class SystemData;
template<typename T> class OptionListComponent;

class GuiThemeConfiguration : public GuiSettings
{
public:
	GuiThemeConfiguration(Window* window, const std::string& systemTheme);

private:
	void loadActivePage();

	typedef std::shared_ptr<OptionListComponent<std::string>> OptionList;

	struct ThemeConfigOption
	{
		std::string defaultSettingName;
		std::string subset;
		OptionList component;
	};

	void addGamelistStyleOption(bool showGridFeatures);
	void addGridSizeOption(bool showGridFeatures);
	void addSubsetOptions(const std::string& viewName, const std::string& tabName = "");
	void addSystemGamelistOptions();
	void addSystemIconOptions();
	void addFileExtensionsOption();
	void addResetEntry();

	// Option propre au système : AUTO / YES / NO
	void addSystemBoolOption(const std::string& title, const std::string& key, bool defaultValue,
		const std::function<void()>& onChanged = nullptr);

	void saveThemeSettings(bool allowReload = true);
	void resetCustomizations();

	SystemData* mSystem;
	std::string mSystemTheme; // vide = configuration globale
	std::map<std::string, ThemeConfigOption> mOptions;
	OptionList mGamelistStyle;
	OptionList mGridSize;

	bool mReloadAll;
};
