#include "GameSettings.h"
#include "SystemConf.h"
#include "Settings.h"
#include "Paths.h"
#include "Log.h"
#include "Scripting.h"
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"

#include <pugixml/src/pugixml.hpp>
#include <cstdio>
#include <set>

#if WIN32
#include <Windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

GameSettings* GameSettings::sInstance = nullptr;

// snes.ratio => snes, "", ratio  |  snes["game.sfc"].ratio => snes, game.sfc, ratio
static bool splitName(const std::string& name, std::string& system, std::string& game, std::string& option)
{
	size_t systemEnd = name.find("[\"");
	size_t dot = name.find('.');

	game = "";

	if (systemEnd != std::string::npos)
	{
		size_t gameEnd = name.rfind("\"].");
		if (gameEnd == std::string::npos || gameEnd <= systemEnd + 2)
			return false;

		game = name.substr(systemEnd + 2, gameEnd - systemEnd - 2);
		dot = gameEnd + 2;
	}
	else
		systemEnd = dot;

	if (dot == std::string::npos || systemEnd == 0)
		return false;

	system = name.substr(0, systemEnd);
	option = name.substr(dot + 1);
	return !option.empty();
}

// These settings also have a dot in their name, but they are not emulation settings : they stay in es_settings.cfg
static bool isInterfaceSetting(const std::string& system, const std::string& option)
{
	// Not a system : global.ratio, audio.bgmusic...
	static const std::set<std::string> prefixes =
	{
		"global", "audio", "backglass", "color_rgb", "controlcenter", "controllers", "display", "dmd", "es", "kodi", "led",
		"option_powerled", "romm", "splash", "subset", "system", "updates", "wifi"
	};

	// Interface settings of a system : snes.sort, snes.ShowTags...
	static const std::set<std::string> options =
	{
		"sort", "ungroup", "defaultView", "gridSize", "FolderViewMode", "IndexDirectoryDepth", "HiddenExt",
		"FavoritesFirst", "ShowHiddenFiles", "ShowParentFolder", "ShowFilenames", "ShowTags", "ShowFlags",
		"ShowManualIcon", "ShowSaveStates", "ShowCheevosIcon", "ShowVersionsIcon", "ShowVersionSelectorOnLaunch",
		"ShowGunIconOnGames", "ShowWheelIconOnGames", "ShowTrackballIconOnGames", "ShowSpinnerIconOnGames",
		"colorization" // snes-renderer.colorization is read in SystemConf
	};

	return prefixes.find(system) != prefixes.cend() || options.find(option) != options.cend();
}

// Write to a temp file, then replace the target: avoids saving truncated file
static bool saveDocument(const pugi::xml_document& doc, const std::string& path)
{
	const std::string tmpPath = path + ".tmp";

#if WIN32
	FILE* file = _wfopen(Utils::String::convertToWideString(tmpPath).c_str(), L"wb");
#else
	FILE* file = fopen(tmpPath.c_str(), "wb");
#endif
	if (file == nullptr)
	{
		LOG(LogError) << "GameSettings : Unable to write " << tmpPath;
		return false;
	}

	pugi::xml_writer_file writer(file);
	doc.save(writer);

	// Data must be on the disk before replacing the previous file
	bool written = fflush(file) == 0 && ferror(file) == 0;
#if WIN32
	written = _commit(_fileno(file)) == 0 && written;
#else
	written = fsync(fileno(file)) == 0 && written;
#endif
	written = fclose(file) == 0 && written;

	bool replaced = false;

#if WIN32
	// In case another process (antivirus, emulatorLauncher...) locks the file for a short time
	for (int i = 0; i < 5 && written && !replaced; i++)
	{
		if (i > 0)
			Sleep(50);

		replaced = MoveFileExW(Utils::String::convertToWideString(tmpPath).c_str(), Utils::String::convertToWideString(path).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
	}
#else
	replaced = written && std::rename(tmpPath.c_str(), path.c_str()) == 0;
#endif

	if (!replaced)
	{
		LOG(LogError) << "GameSettings : Unable to save " << path;
		Utils::FileSystem::removeFile(tmpPath);
	}

	return replaced;
}

// Keep a copy of the last readable file, restore it if the file is damaged
static bool loadDocument(pugi::xml_document& doc, const std::string& path)
{
	const std::string backupPath = path + ".backup";

	pugi::xml_parse_result result = doc.load_file(WINSTRINGW(path).c_str());
	if (result)
	{
		Utils::FileSystem::copyFile(path, backupPath);
		return true;
	}

	LOG(LogError) << "Could not parse " << path << " : " << result.description();
	Utils::FileSystem::copyFile(path, path + ".invalid");

	if (!Utils::FileSystem::exists(backupPath, false) || !doc.load_file(WINSTRINGW(backupPath).c_str()))
		return false;

	LOG(LogWarning) << "Settings restored from " << backupPath;
	Utils::FileSystem::copyFile(backupPath, path);
	return true;
}

GameSettings::GameSettings() : mChanged(false)
{
	mPath = Paths::getGameSettingsFilePath();
	if (mPath.empty())
		return;

	if (Utils::FileSystem::exists(mPath, false))
		loadFile();
	else
		importFromSettings();
}

GameSettings* GameSettings::getInstance()
{
	if (sInstance == nullptr)
		sInstance = new GameSettings();

	return sInstance;
}

std::string GameSettings::get(const std::string& name)
{
	if (mPath.empty() || Utils::String::startsWith(name, "global."))
		return SystemConf::getInstance()->get(name);

	auto it = mValues.find(name);
	return it != mValues.cend() ? it->second : "";
}

bool GameSettings::set(const std::string& name, const std::string& value)
{
	if (mPath.empty() || Utils::String::startsWith(name, "global."))
		return SystemConf::getInstance()->set(name, value);

	const std::string newValue = value == "auto" ? "" : value;
	if (get(name) == newValue)
		return false;

	if (newValue.empty())
		mValues.erase(name);
	else
		mValues[name] = newValue;

	mChanged = true;
	return true;
}

bool GameSettings::save()
{
	if (mPath.empty())
		return SystemConf::getInstance()->saveSystemConf();

	if (!mChanged && mImportedNames.empty())
		return false;

	if (!saveFile())
		return false; // Retry on next save

	mChanged = false;

	if (!mImportedNames.empty())
	{
		// Now that they are saved here, remove them from es_settings.cfg
		for (const auto& name : mImportedNames)
			Settings::getInstance()->setString(name, "");

		mImportedNames.clear();
		Settings::getInstance()->saveFile();
		return true;
	}

	Scripting::fireEvent("config-changed");
	Scripting::fireEvent("settings-changed");
	return true;
}

// Previous versions have these settings in es_settings.cfg : move them
void GameSettings::importFromSettings()
{
	std::string system, game, option;

	for (const auto& name : Settings::getInstance()->getSettingsNames())
	{
		if (!splitName(name, system, game, option))
			continue;

		if (game.empty() && isInterfaceSetting(system, option))
			continue;

		const std::string value = Settings::getInstance()->getString(name);
		if (value.empty())
			continue;

		set(name, value);
		mImportedNames.push_back(name);
	}

	if (mImportedNames.empty())
	{
		saveFile(); // Create the file anyway, the import must be done only once
		return;
	}

	const std::string settingsPath = Paths::getUserEmulationStationPath() + "/es_settings.cfg";
	const std::string copyPath = settingsPath + ".before-gamesettings";

	LOG(LogInfo) << "GameSettings : moving " << mImportedNames.size() << " emulation settings to " << mPath;

	if (!Utils::FileSystem::exists(copyPath, false))
		Utils::FileSystem::copyFile(settingsPath, copyPath);

	if (save())
		Utils::FileSystem::copyFile(mPath, mPath + ".backup");
}

void GameSettings::loadFile()
{
	pugi::xml_document doc;
	if (!loadDocument(doc, mPath))
		return;

	auto loadSettings = [this](const pugi::xml_node& node, const std::string& prefix)
	{
		for (pugi::xml_node setting : node.children("setting"))
		{
			const std::string option = setting.attribute("name").as_string();
			const std::string value = setting.attribute("value").as_string();

			if (!option.empty() && !value.empty())
				mValues[prefix + "." + option] = value;
		}
	};

	for (pugi::xml_node system : doc.child("systemSettings").children("system"))
	{
		const std::string systemName = system.attribute("name").as_string();
		if (systemName.empty())
			continue;

		loadSettings(system, systemName);

		for (pugi::xml_node game : system.children("game"))
		{
			// Same name as FileData::getConfigurationName
			const std::string gameName = Utils::String::replace(Utils::String::replace(game.attribute("name").as_string(), "=", ""), "#", "");
			if (!gameName.empty())
				loadSettings(game, systemName + "[\"" + gameName + "\"]");
		}
	}
}

bool GameSettings::saveFile()
{
	pugi::xml_document doc;
	pugi::xml_node root = doc.append_child("systemSettings");

	std::map<std::string, pugi::xml_node> systems;
	std::map<std::string, pugi::xml_node> games;
	std::string system, game, option;

	// Sorting: 1-the options of the system, 2-the games
	for (const auto& item : mValues)
	{
		if (!splitName(item.first, system, game, option))
			continue;

		pugi::xml_node& systemNode = systems[system];
		if (!systemNode)
		{
			systemNode = root.append_child("system");
			systemNode.append_attribute("name").set_value(system.c_str());
		}

		pugi::xml_node parent = systemNode;

		if (!game.empty())
		{
			pugi::xml_node& gameNode = games[system + "/" + game];
			if (!gameNode)
			{
				gameNode = systemNode.append_child("game");
				gameNode.append_attribute("name").set_value(game.c_str());
			}

			parent = gameNode;
		}

		pugi::xml_node setting = parent.append_child("setting");
		setting.append_attribute("name").set_value(option.c_str());
		setting.append_attribute("value").set_value(item.second.c_str());
	}

	return saveDocument(doc, mPath);
}
