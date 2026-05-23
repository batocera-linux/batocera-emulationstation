#pragma once
#ifndef ES_CORE_MAMENAMES_H
#define ES_CORE_MAMENAMES_H

#include <string>
#include <vector>
#include <unordered_set>
#include <unordered_map>
#include <map>

class SystemData;

enum class ArcadeRomType
{
	NONE = 0,
	VERTICAL = 1,
	LIGHTGUN = 2,
	WHEEL = 4,
	BIOS = 8,
	DEVICE = 16,
	TRACKBALL = 32,
	SPINNER = 64,
};

struct ArcadeRom
{
	ArcadeRom() { type = ArcadeRomType::NONE; }

	std::string displayName;
	std::string cloneOf;
	ArcadeRomType type;
};

class MameNames
{
public:
	static void       init       ();
	static void       deinit     ();
	static MameNames* getInstance();
	std::string       getRealName(const std::string& _mameName);
	const bool        isBiosOrDevice(const std::string& _biosName);	
	const bool        isVertical(const std::string& _nameName);
	std::string       getCloneOf(const std::string& _romName);
	const bool		  isLightgun(const std::string& _nameName, const std::string& systemName, bool isArcade);
  	const bool		  isWheel(const std::string& _nameName, const std::string& systemName, bool isArcade);
    	const bool		  isTrackball(const std::string& _nameName, const std::string& systemName, bool isArcade);
      	const bool		  isSpinner(const std::string& _nameName, const std::string& systemName, bool isArcade);

private:
	 bool matchesGameType(const std::string& name, const std::string& systemName,
		 const std::unordered_map<std::string, std::unordered_set<std::string>>& classificationGames) const;
	 MameNames();
	~MameNames();

	static MameNames* sInstance;

	std::unordered_map<std::string, ArcadeRom> mArcadeRoms;
	std::unordered_map<std::string, std::unordered_set<std::string>> mNonArcadeGames;

	std::unordered_map<std::string, std::unordered_set<std::string>> mNonArcadeGunGames;
  	std::unordered_map<std::string, std::unordered_set<std::string>> mNonArcadeWheelGames;
    	std::unordered_map<std::string, std::unordered_set<std::string>> mNonArcadeTrackballGames;
      	std::unordered_map<std::string, std::unordered_set<std::string>> mNonArcadeSpinnerGames;

}; // MameNames

#endif // ES_CORE_MAMENAMES_H
