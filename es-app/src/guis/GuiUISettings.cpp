#include "guis/GuiUISettings.h"

#include "guis/GuiMenu.h"
#include "components/OptionListComponent.h"
#include "views/ViewController.h"
#include "utils/StringUtil.h"
#include "utils/Platform.h"
#include "CollectionSystemManager.h"
#include "FileData.h"
#include "LocaleES.h"
#include "Scripting.h"
#include "Settings.h"
#include "SystemData.h"
#include "ThemeData.h"
#include "Window.h"
#include "Paths.h"
#include "guis/GuiGeneralScreensaverOptions.h"

#include <fstream>
#include <functional>

GuiUISettings::GuiUISettings(Window* window, GuiMenu* parentMenu)
	: GuiSettings(window, _("USER INTERFACE SETTINGS").c_str(), true), mParentMenu(parentMenu)
{
	addTab(_("APPEARANCE"));
	addTab(_("GAMELIST OPTIONS"));
	addTab(_("ICONS"));
	setOnTabIndexChanged([&] { loadActivePage(); });

	loadActivePage();
	/*
	addAppearanceOptions();
	addDisplayOptions();
	addGamelistOptions();
	addIconOptions();
	*/
	onFinalize([this] { applyChanges(); });
}

void GuiUISettings::loadActivePage()
{
	save();
	clearSaveFuncs();

	mMenu.clear();
	mMenu.clearButtons();

	switch (this->getTabIndex())
	{
	case 0:
		addAppearanceOptions();
		addDisplayOptions();
		break;
	case 1:
		addGamelistOptions();
		break;
	case 2:
		addIconOptions();
		break;
	}
}

void GuiUISettings::addAppearanceOptions()
{
	addGroup(_("APPEARANCE"));

	auto system = ViewController::get()->getState().getSystem();
	if (system == nullptr || ThemeData::getThemeSets().empty())
		return;

	addThemeSetOption(system);
}

void GuiUISettings::addThemeSetOption(SystemData* system)
{
	auto themeSets = ThemeData::getThemeSets();

	auto selectedSet = themeSets.find(Settings::getInstance()->getString("ThemeSet"));
	if (selectedSet == themeSets.end())
		selectedSet = themeSets.begin();

	std::vector<std::string> themeList;
	for (const auto& themeSet : themeSets)
		themeList.push_back(themeSet.first);

	std::sort(themeList.begin(), themeList.end(), [](const std::string& a, const std::string& b)
	{
		return Utils::String::toLower(a).compare(Utils::String::toLower(b)) < 0;
	});

	auto theme_set = std::make_shared<OptionListComponent<std::string>>(mWindow, _("THEME SET"), false);
	for (const auto& themeName : themeList)
		theme_set->add(themeName, themeName, themeName == selectedSet->first);

	addWithLabel(_("THEME SET"), theme_set);
	addSaveFunc([this, theme_set]
	{
		std::string oldTheme = Settings::getInstance()->getString("ThemeSet");
		if (oldTheme == theme_set->getSelected())
			return;

		saveSubsetSettings();

		Settings::getInstance()->setString("ThemeSet", theme_set->getSelected());

		// theme changed without setting options, forcing options to avoid crash/blank theme
		for (auto key : { "ThemeRegionName", "ThemeColorSet", "ThemeIconSet", "ThemeMenu",
			"ThemeSystemView", "ThemeGamelistView", "GamelistViewStyle", "DefaultGridSize" })
			Settings::getInstance()->setString(key, "");

		for (const auto& sm : Settings::getInstance()->getStringMap())
			if (Utils::String::startsWith(sm.first, "subset."))
				Settings::getInstance()->setString(sm.first, "");

		for (auto sys : SystemData::sSystemVector)
			sys->setSystemViewMode("automatic", Vector2f(0, 0));

		loadSubsetSettings(theme_set->getSelected());

		setVariable("reloadCollections", true);
		setVariable("reloadAll", true);
		setVariable("reloadGuiMenu", true);

		Scripting::fireEvent("theme-changed", theme_set->getSelected(), oldTheme);
	});

	if (system->getTheme()->hasSubsets() || system->getTheme()->hasView("grid"))
	{
		addSubMenu(_("THEME CONFIGURATION"), [this, theme_set]
		{
			mParentMenu->openThemeConfiguration(mWindow, this, theme_set);
		});
	}
	else // GameList view style only, acts like Retropie for simple themes
		addGamelistViewStyleOption(system);
}

void GuiUISettings::addGamelistViewStyleOption(SystemData* system)
{
	std::vector<std::pair<std::string, std::string>> styles;
	styles.push_back({ "automatic", _("automatic") });

	for (const auto& view : system->getTheme()->getViewsOfTheme())
		styles.push_back(view);

	auto viewPreference = Settings::getInstance()->getString("GamelistViewStyle");
	if (!system->getTheme()->hasView(viewPreference))
		viewPreference = "automatic";

	auto gamelist_style = std::make_shared<OptionListComponent<std::string>>(mWindow, _("GAMELIST VIEW STYLE"), false);
	for (const auto& style : styles)
		gamelist_style->add(style.second, style.first, viewPreference == style.first);

	addWithLabel(_("GAMELIST VIEW STYLE"), gamelist_style);
	addSaveFunc([this, gamelist_style]
	{
		if (Settings::getInstance()->setString("GamelistViewStyle", gamelist_style->getSelected()))
		{
			setVariable("reloadAll", true);
			setVariable("reloadGuiMenu", true);
		}
	});
}

void GuiUISettings::addDisplayOptions()
{
	addGroup(_("DISPLAY OPTIONS"));
	addEntry(_("SCREENSAVER SETTINGS"), true, std::bind(&GuiUISettings::openScreensaverOptions, this));
	addOptionList(_("LIST TRANSITION"), { { _("auto"), "auto" },{ _("fade"), "fade" },{ _("slide"), "slide" },{ _("fade & slide"), "fade & slide" },{ _("instant"), "instant" } }, "TransitionStyle", true);
	addOptionList(_("GAME LAUNCH TRANSITION"), { { _("auto"), "auto" },{ _("fade"), "fade" },{ _("fast fade"), "fast fade" },{ _("slide"), "slide" },{ _("fast slide"), "fast slide" },{ _("instant"), "instant" } }, "GameTransitionStyle", true);

	addSwitch(_("GAME MEDIAS DURING FAST SCROLLING"), "ScrollLoadMedias", false);
	addSwitch(_("SHOW CLOCK"), "DrawClock", true);
	addSwitch(_("ON-SCREEN HELP"), "ShowHelpPrompts", true, [this] { setVariable("reloadAll", true); });

	if (Utils::Platform::queryBatteryInformation().hasBattery)
		addOptionList(_("SHOW BATTERY STATUS"), { { _("NO"), "" },{ _("ICON"), "icon" },{ _("ICON AND TEXT"), "text" } }, "ShowBattery", true);
}

void GuiUISettings::addGamelistOptions()
{
	auto reloadAll = [this] { setVariable("reloadAll", true); };

	addGroup(_("GAMELIST OPTIONS"));
	addSwitch(_("SHOW FAVORITES ON TOP"), "FavoritesFirst", true, reloadAll);
	addSwitch(_("SHOW HIDDEN FILES"), "ShowHiddenFiles", true, reloadAll);
	addOptionList(_("SHOW FOLDERS"), { { _("always"), "always" },{ _("never"), "never" },{ _("having multiple games"), "having multiple games" } }, "FolderViewMode", true, reloadAll);
	addSwitch(_("SHOW FOLDERS FIRST"), "ShowFoldersFirst", true, reloadAll);
	addSwitch(_("SHOW '..' PARENT FOLDER"), "ShowParentFolder", true, reloadAll);
	addSwitch(_("SHOW FILENAMES INSTEAD"), "ShowFilenames", true, [this]
	{
		SystemData::resetSettings();
		FileData::resetSettings();

		setVariable("reloadCollections", true);
		setVariable("reloadAll", true);
	});
	addSwitch(_("IGNORE LEADING ARTICLES WHEN SORTING"), _("Ignore 'The' and 'A' if at the start."), "IgnoreLeadingArticles", true, reloadAll);
}

void GuiUISettings::addIconOptions()
{
	auto reloadAll = [this] { setVariable("reloadAll", true); };

	addGroup(_("ICONS"));
	addOptionList(_("SHOW TAGS ICONS"), { { _("BEFORE NAME"), "auto" },{ _("AFTER NAME"), "1" },{ _("NO"), "2" } }, "ShowTags", true, reloadAll);
	addOptionList(_("SHOW REGION FLAG"), { { _("NO"), "auto" },{ _("BEFORE NAME"), "1" },{ _("AFTER NAME"), "2" } }, "ShowFlags", true, reloadAll);
	addSwitch(_("SHOW SAVESTATE ICON"), "ShowSaveStates", true, reloadAll);
	addSwitch(_("SHOW MANUAL ICON"), "ShowManualIcon", true, reloadAll);
	addSwitch(_("SHOW MULTIPLE VERSIONS ICON"), "ShowVersionsIcon", true, reloadAll);
	addSwitch(_("SHOW RETROACHIEVEMENTS ICON"), "ShowCheevosIcon", true, reloadAll);
	addSwitch(_("SHOW GUN ICON"), "ShowGunIconOnGames", true, reloadAll);
	addSwitch(_("SHOW WHEEL ICON"), "ShowWheelIconOnGames", true, reloadAll);
	addSwitch(_("SHOW TRACKBALL ICON"), "ShowTrackballIconOnGames", true, reloadAll);
	addSwitch(_("SHOW SPINNER ICON"), "ShowSpinnerIconOnGames", true, reloadAll);
}

void GuiUISettings::applyChanges()
{
	if (getVariable("reloadCollections"))
		CollectionSystemManager::get()->updateSystemsList();

	// Copies locales : delete mParentMenu et pushGui ne doivent pas dépendre de this
	Window* window = mWindow;
	GuiMenu* parentMenu = mParentMenu;
	const bool reloadGuiMenu = getVariable("reloadGuiMenu");

	if (getVariable("reloadAll"))
	{
		ViewController::get()->reloadAll(window);
		window->closeSplashScreen();
	}

	if (reloadGuiMenu)
	{
		delete parentMenu;
		window->pushGui(new GuiMenu(window));
	}
}

void GuiUISettings::loadSubsetSettings(const std::string& themeName)
{
	std::string path = Paths::getUserEmulationStationPath() + "/themesettings";
	if (!Utils::FileSystem::exists(path))
		Utils::FileSystem::createDirectory(path);

	std::string fileName = path + "/" + themeName + ".cfg";
	if (!Utils::FileSystem::exists(fileName))
		return;

	std::string line;
	std::ifstream systemConf(fileName);
	if (systemConf && systemConf.is_open())
	{
		while (std::getline(systemConf, line, '\r'))
		{
			int idx = line.find("=");
			if (idx == std::string::npos || line.find("#") == 0 || line.find(";") == 0)
				continue;

			std::string name = line.substr(0, idx);
			std::string value = line.substr(idx + 1);
			if (!name.empty() && !value.empty())
			{
				if (name == "colorset")
					Settings::getInstance()->setString("ThemeColorSet", value);
				else if (name == "iconset")
					Settings::getInstance()->setString("ThemeIconSet", value);
				else if (name == "menu")
					Settings::getInstance()->setString("ThemeMenu", value);
				else if (name == "systemview")
					Settings::getInstance()->setString("ThemeSystemView", value);
				else if (name == "gamelistview")
					Settings::getInstance()->setString("ThemeGamelistView", value);
				else if (name == "region")
					Settings::getInstance()->setString("ThemeRegionName", value);
				else if (name == "GamelistViewStyle")
					Settings::getInstance()->setString("GamelistViewStyle", value);
				else if (name == "DefaultGridSize")
					Settings::getInstance()->setString("DefaultGridSize", value);
				else if (name.find(".defaultView") != std::string::npos)
					Settings::getInstance()->setString(name, value);
				else if (name.find(".gridSize") != std::string::npos)
					Settings::getInstance()->setString(name, value);
				else if (Utils::String::startsWith(name, "subset."))
					Settings::getInstance()->setString(name, value);
			}
		}
		systemConf.close();

		for (auto system : SystemData::sSystemVector)
		{
			auto defaultView = Settings::getInstance()->getString(system->getName() + ".defaultView");
			auto gridSizeOverride = Vector2f::parseString(Settings::getInstance()->getString(system->getName() + ".gridSize"));
			system->setSystemViewMode(defaultView, gridSizeOverride, false);
		}
	}
	else
		LOG(LogError) << "Unable to open " << fileName;
}

void GuiUISettings::saveSubsetSettings()
{
	auto currentSystem = ViewController::get()->getState().getSystem();
	if (currentSystem == nullptr || currentSystem->getTheme() == nullptr)
		return;

	std::string fileData;

	auto subsets = currentSystem->getTheme()->getSubSetNames();
	for (auto subset : subsets)
	{
		std::string name = subset;
		std::string value;

		if (name == "colorset")
			value = Settings::getInstance()->getString("ThemeColorSet");
		else if (name == "iconset")
			value = Settings::getInstance()->getString("ThemeIconSet");
		else if (name == "menu")
			value = Settings::getInstance()->getString("ThemeMenu");
		else if (name == "systemview")
			value = Settings::getInstance()->getString("ThemeSystemView");
		else if (name == "gamelistview")
			value = Settings::getInstance()->getString("ThemeGamelistView");
		else if (name == "region")
			value = Settings::getInstance()->getString("ThemeRegionName");
		else
		{
			value = Settings::getInstance()->getString("subset." + name);
			name = "subset." + name;
		}

		if (!value.empty())
			fileData += name + "=" + value + "\r";

		for (auto system : SystemData::sSystemVector)
		{
			value = Settings::getInstance()->getString("subset." + system->getThemeFolder() + "." + subset);
			if (!value.empty())
				fileData += "subset." + system->getThemeFolder() + "." + subset + "=" + value + "\r";
		}
	}

	if (!Settings::getInstance()->getString("GamelistViewStyle").empty() && Settings::getInstance()->getString("GamelistViewStyle") != "automatic")
		fileData += "GamelistViewStyle=" + Settings::getInstance()->getString("GamelistViewStyle") + "\r";

	if (!Settings::getInstance()->getString("DefaultGridSize").empty())
		fileData += "DefaultGridSize=" + Settings::getInstance()->getString("DefaultGridSize") + "\r";

	for (auto system : SystemData::sSystemVector)
	{
		auto defaultView = Settings::getInstance()->getString(system->getName() + ".defaultView");
		if (!defaultView.empty())
			fileData += system->getName() + ".defaultView=" + defaultView + "\r";

		auto gridSizeOverride = Settings::getInstance()->getString(system->getName() + ".gridSize");
		if (!gridSizeOverride.empty())
			fileData += system->getName() + ".gridSize=" + gridSizeOverride + "\r";
	}

	std::string path = Paths::getUserEmulationStationPath() + "/themesettings";
	if (!Utils::FileSystem::exists(path))
		Utils::FileSystem::createDirectory(path);

	std::string themeSet = Settings::getInstance()->getString("ThemeSet");
	std::string fileName = path + "/" + themeSet + ".cfg";

	if (fileData.empty())
	{
		if (Utils::FileSystem::exists(fileName))
			Utils::FileSystem::removeFile(fileName);
	}
	else
		Utils::FileSystem::writeAllText(fileName, fileData);

}

void GuiUISettings::openScreensaverOptions()
{
	mWindow->pushGui(new GuiGeneralScreensaverOptions(mWindow));
}

std::vector<HelpPrompt> GuiUISettings::getHelpPrompts()
{
	std::vector<HelpPrompt> prompts;
	prompts.push_back(HelpPrompt(BUTTON_BACK, _("BACK")));
	prompts.push_back(HelpPrompt("start", _("CLOSE")));
	return prompts;
}
