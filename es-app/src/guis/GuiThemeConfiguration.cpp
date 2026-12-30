#include "GuiThemeConfiguration.h"

#include <algorithm>
#include <cstdlib>

#include "guis/GuiGamelistOptions.h"
#include "components/OptionListComponent.h"
#include "components/TextComponent.h"
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"
#include "views/ViewController.h"
#include "views/gamelist/IGameListView.h"
#include "CollectionSystemManager.h"
#include "FileData.h"
#include "LocaleES.h"
#include "Paths.h"
#include "Settings.h"
#include "SystemData.h"
#include "ThemeData.h"
#include "Window.h"

GuiThemeConfiguration::GuiThemeConfiguration(Window* window, const std::string& systemTheme)
	: GuiSettings(window, (systemTheme.empty() ? _("THEME CONFIGURATION") : _("VIEW CUSTOMIZATION")).c_str(), true),
	mSystem(ViewController::get()->getState().getSystem()), mSystemTheme(systemTheme), mReloadAll(false)
{
	auto theme = mSystem->getTheme();
	auto themeSubSets = theme->getSubSets();

	std::vector<std::string> tabsNames;
	for (auto subset : themeSubSets)
	{
		if (!subset.tab.empty() && std::find(tabsNames.cbegin(), tabsNames.cend(), subset.tab) == tabsNames.cend())
			tabsNames.push_back(subset.tab);
	}

	addTab(_("OPTIONS"));

	if (tabsNames.size())
	{
		for (auto tab : tabsNames)
			addTab(tab);
	}

	setOnTabIndexChanged([&] { loadActivePage(); });
	loadActivePage();

	onFinalize([this] { saveThemeSettings(); });
}

void GuiThemeConfiguration::loadActivePage()
{
	auto theme = mSystem->getTheme();

	std::string viewName;
	bool showGridFeatures = true;
	if (!mSystemTheme.empty())
	{
		viewName = ViewController::get()->getGameListView(mSystem)->getName();
		showGridFeatures = (viewName == "grid" || theme->getCustomViewBaseType(viewName) == "grid");
	}
	
	saveThemeSettings(false);

	clearSaveFuncs();

	mMenu.clear();
	mMenu.clearButtons();

	switch (this->getTabIndex())
	{
	case 0:
		addGamelistStyleOption(showGridFeatures);
		addGridSizeOption(showGridFeatures);
		addSubsetOptions(viewName);

		if (mSystemTheme.empty())
			addResetEntry();
		else
		{
			addSystemGamelistOptions();
			addSystemIconOptions();
			addFileExtensionsOption();
		}
		break;
	default:
		auto tabName = mMenu.getSelectedTab();
		addSubsetOptions(viewName, tabName);
		break;
	}

	mMenu.addButton(_("BACK"), _("go back"), [this] { close(); });
}

void GuiThemeConfiguration::addGamelistStyleOption(bool showGridFeatures)
{
	auto theme = mSystem->getTheme();

	if (mSystemTheme.empty() || (showGridFeatures && theme->hasView("grid")))
		addGroup(_("GAMELIST STYLE"));

	if (!mSystemTheme.empty())
		return;

	mGamelistStyle = std::make_shared<OptionListComponent<std::string>>(mWindow, _("GAMELIST VIEW STYLE"), false);

	std::vector<std::pair<std::string, std::string>> styles;
	styles.push_back({ "automatic", _("automatic") });

	auto views = theme->getViewsOfTheme();
	for (const auto& view : views)
	{
		if (view.first == "basic" || view.first == "detailed" || view.first == "grid" || view.first == "video" || view.first == "gamecarousel")
			styles.push_back({ view.first, _(view.first.c_str()) });
		else
			styles.push_back(view);
	}

	auto preference = Settings::getInstance()->getString("GamelistViewStyle");
	if (!theme->hasView(preference))
		preference = "automatic";

	for (const auto& style : styles)
		mGamelistStyle->add(style.second, style.first, preference == style.first);

	if (!mGamelistStyle->hasSelection())
		mGamelistStyle->selectFirstItem();

	if (views.size() > 1)
		addWithLabel(_("GAMELIST VIEW STYLE"), mGamelistStyle);
}

void GuiThemeConfiguration::addGridSizeOption(bool showGridFeatures)
{
	if (!showGridFeatures || !mSystem->getTheme()->hasView("grid"))
		return;

	Vector2f gridOverride = mSystemTheme.empty() ?
		Vector2f::parseString(Settings::getInstance()->getString("DefaultGridSize")) :
		mSystem->getGridSizeOverride();

	auto current = std::to_string((int)gridOverride.x()) + "x" + std::to_string((int)gridOverride.y());

	mGridSize = std::make_shared<OptionListComponent<std::string>>(mWindow, _("DEFAULT GRID SIZE"), false);

	bool found = false;
	for (const auto& size : GuiGamelistOptions::gridSizes)
	{
		bool selected = (gridOverride == Vector2f(0, 0) && size == "automatic") || current == size;
		if (selected)
			found = true;

		mGridSize->add(_(size.c_str()), size, selected);
	}

	if (!found)
		mGridSize->selectFirstItem();

	addWithLabel(_("DEFAULT GRID SIZE"), mGridSize);
}

void GuiThemeConfiguration::addSubsetOptions(const std::string& viewName, const std::string& tabName)
{
	auto theme = mSystem->getTheme();
	auto themeSubSets = theme->getSubSets();
	auto subsetNames = theme->getSubSetNames(viewName);

	// push appliesTo at end of list
	std::stable_sort(subsetNames.begin(), subsetNames.end(), [&themeSubSets](const std::string& a, const std::string& b)
	{
		auto sa = ThemeData::getSubSet(themeSubSets, a);
		auto sb = ThemeData::getSubSet(themeSubSets, b);

		bool aHasApplies = sa.size() > 0 && !sa.cbegin()->appliesTo.empty();
		bool bHasApplies = sb.size() > 0 && !sb.cbegin()->appliesTo.empty();

		return aHasApplies < bHasApplies;
	});

	const std::map<std::string, std::string> settingNames =
	{
		{ "colorset", "ThemeColorSet" }, { "iconset", "ThemeIconSet" }, { "menu", "ThemeMenu" },
		{ "systemview", "ThemeSystemView" }, { "gamelistview", "ThemeGamelistView" }, { "region", "ThemeRegionName" }
	};

	bool hasThemeOptionGroup = false;
	bool hasApplyToGroup = false;

	for (const std::string& subset : subsetNames)
	{
		auto known = settingNames.find(subset);
		std::string settingName = known != settingNames.cend() ? known->second : "subset." + subset;
		std::string key = mSystemTheme.empty() ? settingName : "subset." + mSystemTheme + "." + subset;

		auto sets = ThemeData::getSubSet(themeSubSets, subset);
		if (sets.size() == 0)
		{
			mOptions[key] = ThemeConfigOption();
			continue;
		}

		if (sets[0].tab != tabName)
			continue;

		auto selectedName = Settings::getInstance()->getString(key);
		if (!mSystemTheme.empty() && selectedName.empty())
			selectedName = Settings::getInstance()->getString(settingName);

		std::string title = sets.cbegin()->subSetDisplayName;
		std::string fallbackTitle = _(("THEME " + Utils::String::toUpper(subset)).c_str());

		auto item = std::make_shared<OptionListComponent<std::string>>(mWindow, title.empty() ? fallbackTitle : title, false);
		item->setTag(key);

		std::string defaultName;
		bool hasSelected = false;
		for (const auto& set : sets)
		{
			if (!mSystemTheme.empty())
			{
				std::string defaultValue = Settings::getInstance()->getString(settingName);
				if (defaultValue.empty())
					defaultValue = theme->getDefaultSubSetValue(subset);

				if (set.name == defaultValue)
					defaultName = Utils::String::toUpper(set.displayName);
			}

			// en cas de noms en double, seul le premier est sélectionné
			bool selected = !hasSelected && set.name == selectedName;
			hasSelected = hasSelected || selected;
			item->add(set.displayName, set.name, selected);
		}

		if (!hasSelected)
			item->selectFirstItem();

		mOptions[key] = { settingName, subset, item };

		if (title.empty())
		{
			if (!hasThemeOptionGroup)
			{
				hasThemeOptionGroup = true;
				addGroup(_("THEME OPTIONS"));
			}

			addWithLabel(fallbackTitle, item);
			continue;
		}

		const auto& appliesTo = sets.cbegin()->appliesTo;

		std::string prefix;
		if (mSystemTheme.empty())
		{
			for (const auto& view : appliesTo)
			{
				std::string name = theme->getViewDisplayName(view);
				if (!name.empty())
					prefix += (prefix.empty() ? "" : ", ") + name;
			}

			prefix = Utils::String::toUpper(prefix);
		}

		if (appliesTo.size() > 0 && !hasApplyToGroup)
		{
			hasApplyToGroup = true;
			addGroup(_("GAMELIST THEME OPTIONS"));
		}
		else if (appliesTo.size() == 0 && !hasThemeOptionGroup)
		{
			hasThemeOptionGroup = true;
			addGroup(_("THEME OPTIONS"));
		}

		if (title == "-" && item->size() <= 1)
		{
			ComponentListRow row;
			row.selectable = false;

			auto text = std::make_shared<TextComponent>(mWindow, "", ThemeData::getMenuTheme()->TextSmall.font, 0);
			text->setLineSpacing(1.0f);
			row.addElement(text, true);

			addRow(row);
		}
		else if (!prefix.empty())
			addWithDescription(title, prefix, item);
		else if (!defaultName.empty())
			addWithDescription(title, _("DEFAULT VALUE") + " : " + defaultName, item);
		else
			addWithLabel(title, item);
	}
}

void GuiThemeConfiguration::addSystemBoolOption(const std::string& title, const std::string& key, bool defaultValue,
	const std::function<void()>& onChanged)
{
	const std::string settingKey = mSystem->getName() + "." + key;
	const std::string current = Settings::getInstance()->getString(settingKey);

	auto list = std::make_shared<OptionListComponent<std::string>>(mWindow, title, false);
	list->add(_("AUTO"), "", current == "" || current == "auto");
	list->add(_("YES"), "1", current == "1");
	list->add(_("NO"), "0", current == "0");

	addWithDescription(title, _("DEFAULT VALUE") + " : " + (defaultValue ? _("YES") : _("NO")), list);
	addSaveFunc([this, list, settingKey, onChanged]
	{
		if (!Settings::getInstance()->setString(settingKey, list->getSelected()))
			return;

		if (onChanged)
			onChanged();

		setVariable("reloadAll", true);
	});
}

void GuiThemeConfiguration::addSystemGamelistOptions()
{
	addGroup(_("GAMELIST OPTIONS"));

	addSystemBoolOption(_("SHOW FAVORITES ON TOP"), "FavoritesFirst", Settings::getInstance()->getBool("FavoritesFirst"));
	addSystemBoolOption(_("SHOW HIDDEN FILES"), "ShowHiddenFiles", Settings::ShowHiddenFiles());

	// Directory depth to index
	const std::string depthKey = mSystem->getName() + ".IndexDirectoryDepth";
	auto globalDepth = Settings::IndexDirectoryDepth();
	auto defDepth = globalDepth <= 0 ? _("UNLIMITED") : std::to_string(globalDepth);
	auto curDepth = Settings::getInstance()->getString(depthKey);

	auto dirDepth = std::make_shared<OptionListComponent<std::string>>(mWindow, _("DIRECTORY DEPTH TO INDEX"), false);
	dirDepth->add(_("AUTO"), "", curDepth == "" || curDepth == "auto");
	dirDepth->add(_("UNLIMITED"), "0", curDepth == "0");
	for (int i = 1; i <= 10; i++)
		dirDepth->add(std::to_string(i), std::to_string(i), curDepth == std::to_string(i));
	if (!dirDepth->hasSelection()) // keep a hand-edited value (e.g. "15") selectable
		dirDepth->add(curDepth, curDepth, true);

	addWithDescription(_("DIRECTORY DEPTH TO INDEX"), _("DEFAULT VALUE") + " : " + defDepth, dirDepth);
	addSaveFunc([this, dirDepth, depthKey]
	{
		if (Settings::getInstance()->setString(depthKey, dirDepth->getSelected()))
		{
			setVariable("reloadAll", true);
			setVariable("forceReloadGames", true);
		}
	});

	// Folder View Mode
	const std::string folderKey = mSystem->getName() + ".FolderViewMode";
	auto globalFolder = Settings::getInstance()->getString("FolderViewMode");
	auto defFolder = globalFolder.empty() ? std::string() : Utils::String::toUpper(_(globalFolder.c_str()));
	auto curFolder = Settings::getInstance()->getString(folderKey);

	auto folders = std::make_shared<OptionListComponent<std::string>>(mWindow, _("SHOW FOLDERS"), false);
	folders->add(_("AUTO"), "", curFolder == "" || curFolder == "auto");
	folders->add(_("always"), "always", curFolder == "always");
	folders->add(_("never"), "never", curFolder == "never");
	folders->add(_("having multiple games"), "having multiple games", curFolder == "having multiple games");

	addWithDescription(_("SHOW FOLDERS"), _("DEFAULT VALUE") + " : " + defFolder, folders);
	addSaveFunc([this, folders, folderKey]
	{
		if (Settings::getInstance()->setString(folderKey, folders->getSelected()))
			setVariable("reloadAll", true);
	});

	addSystemBoolOption(_("SHOW '..' PARENT FOLDER"), "ShowParentFolder", Settings::getInstance()->getBool("ShowParentFolder"));
}

void GuiThemeConfiguration::addSystemIconOptions()
{
	addGroup(_("ICONS"));

	// Liste à valeurs personnalisées (tags et drapeaux)
	auto addIconList = [this](const std::string& title, const std::string& key, const std::string& defLabel,
		const std::vector<std::pair<std::string, std::string>>& values)
	{
		const std::string settingKey = mSystem->getName() + "." + key;

		auto list = std::make_shared<OptionListComponent<std::string>>(mWindow, title, false);
		list->addRange(values, Settings::getInstance()->getString(settingKey));

		addWithDescription(title, _("DEFAULT VALUE") + " : " + defLabel, list);
		addSaveFunc([this, list, settingKey]
		{
			if (Settings::getInstance()->setString(settingKey, list->getSelected()))
				setVariable("reloadAll", true);
		});
	};

	auto tags = Settings::getInstance()->getString("ShowTags");
	addIconList(_("SHOW TAGS ICONS"), "ShowTags",
		tags == "1" ? _("AFTER NAME") : tags == "2" ? _("NO") : _("BEFORE NAME"),
		{ { _("AUTO"), "auto" },{ _("BEFORE NAME"), "0" },{ _("AFTER NAME"), "1" },{ _("NO"), "2" } });

	auto flags = Settings::getInstance()->getString("ShowFlags");
	addIconList(_("SHOW REGION FLAG"), "ShowFlags",
		flags == "1" ? _("BEFORE NAME") : flags == "2" ? _("AFTER NAME") : _("NO"),
		{ { _("AUTO"), "auto" },{ _("NO"), "0" },{ _("BEFORE NAME"), "1" },{ _("AFTER NAME"), "2" } });

	auto settings = Settings::getInstance();
	addSystemBoolOption(_("SHOW SAVESTATE ICON"), "ShowSaveStates", settings->getBool("ShowSaveStates"));
	addSystemBoolOption(_("SHOW MANUAL ICON"), "ShowManualIcon", settings->getBool("ShowManualIcon"));
	addSystemBoolOption(_("SHOW RETROACHIEVEMENTS ICON"), "ShowCheevosIcon", settings->getBool("ShowCheevosIcon"));
	addSystemBoolOption(_("SHOW GUN ICON"), "ShowGunIconOnGames", settings->getBool("ShowGunIconOnGames"));
	addSystemBoolOption(_("SHOW WHEEL ICON"), "ShowWheelIconOnGames", settings->getBool("ShowWheelIconOnGames"));
	addSystemBoolOption(_("SHOW TRACKBALL ICON"), "ShowTrackballIconOnGames", settings->getBool("ShowTrackballIconOnGames"));
	addSystemBoolOption(_("SHOW SPINNER ICON"), "ShowSpinnerIconOnGames", settings->getBool("ShowSpinnerIconOnGames"));

	addSystemBoolOption(_("SHOW FILENAMES INSTEAD"), "ShowFilenames", settings->getBool("ShowFilenames"), []
	{
		SystemData::resetSettings();
		FileData::resetSettings();
	});
}

void GuiThemeConfiguration::addFileExtensionsOption()
{
	if (mSystem->isCollection() || !mSystem->isGameSystem())
		return;

	auto toId = [](const std::string& ext) { return Utils::String::toLower(Utils::String::replace(ext, ".", "")); };

	auto hidden = Utils::String::split(Settings::getInstance()->getString(mSystem->getName() + ".HiddenExt"), ';');

	auto list = std::make_shared<OptionListComponent<std::string>>(mWindow, _("FILE EXTENSIONS"), true);
	for (const auto& ext : mSystem->getExtensions())
	{
		std::string id = toId(ext);
		list->add(ext, id, std::find(hidden.cbegin(), hidden.cend(), id) == hidden.cend());
	}

	addWithLabel(_("FILE EXTENSIONS"), list);
	addSaveFunc([this, list, toId]
	{
		std::string value;
		auto selected = list->getSelectedObjects();

		for (const auto& ext : mSystem->getExtensions())
		{
			std::string id = toId(ext);
			if (std::find(selected.cbegin(), selected.cend(), id) == selected.cend())
				value += (value.empty() ? "" : ";") + id;
		}

		if (Settings::getInstance()->setString(mSystem->getName() + ".HiddenExt", value))
		{
			Settings::getInstance()->saveFile();
			setVariable("reloadAll", true);
			setVariable("forceReloadGames", true);
		}
	});
}

void GuiThemeConfiguration::addResetEntry()
{
	addGroup(_("TOOLS"));
	addEntry(_("RESET CUSTOMIZATIONS"), false, [this]
	{
		setVariable("resetTheme", true);
		setVariable("reloadAll", true);
		close();
	});
}

void GuiThemeConfiguration::saveThemeSettings(bool allowReload)
{
	if (mMenu.size() == 0)
		return;

	const bool global = mSystemTheme.empty();

	for (const auto& option : mOptions)
	{
		const ThemeConfigOption& opt = option.second;
		std::string value;

		if (opt.component != nullptr)
		{
			value = opt.component->getSelected();

			if (!global && !value.empty())
			{
				std::string defaultValue = Settings::getInstance()->getString(opt.defaultSettingName);
				if (defaultValue.empty())
					defaultValue = mSystem->getTheme()->getDefaultSubSetValue(opt.subset);

				if (value == defaultValue)
					value = "";
			}
			else if (global && value == mSystem->getTheme()->getDefaultSubSetValue(opt.subset))
				value = "";
		}

		if (value != Settings::getInstance()->getString(option.first))
			mReloadAll |= Settings::getInstance()->setString(option.first, value);
	}

	Vector2f gridSizeOverride(0, 0);
	std::string gridValue;

	if (mGridSize != nullptr)
	{
		std::string str = mGridSize->getSelected();
		size_t divider = str.find('x');
		if (divider != std::string::npos)
		{
			gridSizeOverride = Vector2f((float)atof(str.substr(0, divider).c_str()), (float)atof(str.substr(divider + 1).c_str()));
			gridValue = Utils::String::replace(Utils::String::replace(gridSizeOverride.toString(), ".000000", ""), "0 0", "");
		}
	}

	if (global)
	{
		mReloadAll |= Settings::getInstance()->setString("DefaultGridSize", gridValue);
		mReloadAll |= Settings::getInstance()->setString("GamelistViewStyle", mGamelistStyle == nullptr ? "" : mGamelistStyle->getSelected());
	}
	else
	{
		std::string viewMode = mGamelistStyle == nullptr ? mSystem->getSystemViewMode() : mGamelistStyle->getSelected();
		mReloadAll |= mSystem->setSystemViewMode(viewMode, gridSizeOverride);
	}

	if (getVariable("resetTheme"))
		resetCustomizations();

	if (!mReloadAll && !getVariable("reloadAll"))
		return;

	if (!allowReload)
		return;

	mReloadAll = false;

	if (getVariable("forceReloadGames"))
		ViewController::reloadAllGames(mWindow, false);
	else if (global)
	{
		CollectionSystemManager::get()->updateSystemsList();
		ViewController::get()->reloadAll(mWindow);
		mWindow->closeSplashScreen();
	}
	else
	{
		mSystem->loadTheme();
		mSystem->resetFilters();

		ViewController::get()->reloadSystemListViewTheme(mSystem);
		ViewController::get()->reloadGameListView(mSystem);
	}
}

void GuiThemeConfiguration::resetCustomizations()
{
	auto settings = Settings::getInstance();

	for (auto key : { "GamelistViewStyle", "DefaultGridSize", "ThemeRegionName", "ThemeColorSet", "ThemeIconSet", "ThemeMenu", "ThemeSystemView", "ThemeGamelistView" })
		settings->setString(key, "");

	for (const auto& sm : settings->getStringMap())
		if (Utils::String::startsWith(sm.first, "subset."))
			settings->setString(sm.first, "");

	for (auto system : SystemData::sSystemVector)
	{
		system->setSystemViewMode("automatic", Vector2f(0, 0));

		if (settings->setString(system->getName() + ".IndexDirectoryDepth", ""))
		{
			setVariable("reloadAll", true);
			setVariable("forceReloadGames", true);
		}

		for (auto key : { ".FavoritesFirst", ".ShowHiddenFiles", ".FolderViewMode", ".ShowFilenames", ".ShowParentFolder" })
			settings->setString(system->getName() + key, "");
	}

	settings->saveFile();

	std::string path = Paths::getUserEmulationStationPath() + "/themesettings/" + settings->getString("ThemeSet") + ".cfg";
	if (Utils::FileSystem::exists(path))
		Utils::FileSystem::removeFile(path);
}
