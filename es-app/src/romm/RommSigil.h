#pragma once
#ifndef ES_APP_ROMM_ROMM_SIGIL_H
#define ES_APP_ROMM_ROMM_SIGIL_H

#include <map>
#include <string>
#include <vector>

namespace Romm
{
	struct SigilTarget
	{
		std::string layout;
		std::string platform;
		std::string root;
		std::map<std::string, std::string> folders;
		std::vector<std::pair<std::string, std::string>> options;
		std::string romPath;
		bool ids = false;
		std::string titleId; // RomM's, for discs sigil can't read
		std::string sessionState; // collect against this state instead of the kept one
		std::string profile; // the user the emulator signs in, when several exist
		std::string unitName; // restore: the file name RomM stored the unit under

		bool valid() const { return !layout.empty(); }
	};

	struct SigilUnit
	{
		bool ok = false;
		std::string error;
		std::string bytes;
		std::string artifact;
		std::string shape;
		std::string contentHash;
		std::string identityHash;
		std::string state;
		std::vector<std::string> files;
		std::vector<std::string> unowned; // changed since the state first
		size_t unownedChanged = 0;
	};

	class RommSigil
	{
	public:
		static SigilTarget target(const std::string& system, const std::string& emulator, const std::string& core,
			const std::string& romPath, const std::string& savesPath);

		static SigilUnit collect(const SigilTarget& target);
		static bool restore(const SigilTarget& target, const std::string& unit, std::string& error);

		static void keepState(const SigilTarget& target, const std::string& state);

		// Saves with no known owner taken as this game's, by the names collect reported
		static void claim(const SigilTarget& target, const std::vector<std::string>& names);

		static std::string absolutePath(const SigilTarget& target, const std::string& relative);

		static std::vector<std::string> gameIds(const std::string& romPath, const std::string& platform);

		static void setPaths(const std::string& configsPath, const std::string& biosPath, const std::string& statePath,
			const std::string& mupenDatabase = "/usr/share/mupen64plus/mupen64plus.ini");
	};
}

#endif
