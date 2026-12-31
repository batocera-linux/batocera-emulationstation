#pragma once
#ifndef ES_CORE_GAMESETTINGS_H
#define ES_CORE_GAMESETTINGS_H

#include <map>
#include <string>
#include <vector>

// Emulation settings of systems & games, saved in es_gamesettings.cfg.
// Names : snes.ratio (system), snes["game.sfc"].ratio (game)
// When there is no es_gamesettings.cfg (batocera), everything is in SystemConf.
class GameSettings
{
public:
	static GameSettings* getInstance();

	std::string get(const std::string& name);
	bool set(const std::string& name, const std::string& value);
	bool save();

private:
	GameSettings();
	static GameSettings* sInstance;

	void importFromSettings();
	void loadFile();
	bool saveFile();

	std::string mPath;
	std::map<std::string, std::string> mValues;
	std::vector<std::string> mImportedNames; // Still in es_settings.cfg
	bool mChanged;
};

#endif // ES_CORE_GAMESETTINGS_H
