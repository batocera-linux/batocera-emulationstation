#include "romm/RommSigil.h"

#include "romm/RommConfig.h"
#include "romm/RommSaveLayout.h"
#include "Log.h"
#include "SystemConf.h"
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"
#include "utils/md5.h"

extern "C" {
#include "sigil.h"
}

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <mutex>
#include <set>

namespace Romm
{
	static std::mutex sPathsMutex;
	static std::string sConfigsPath = "/userdata/system/configs";
	static std::string sBiosPath = "/userdata/bios";
	static std::string sStatePath;
	static std::string sMupenDatabase = "/usr/share/mupen64plus/mupen64plus.ini";

	void RommSigil::setPaths(const std::string& configsPath, const std::string& biosPath, const std::string& statePath, const std::string& mupenDatabase)
	{
		std::unique_lock<std::mutex> lock(sPathsMutex);
		sConfigsPath = configsPath;
		sBiosPath = biosPath;
		sStatePath = statePath;
		sMupenDatabase = mupenDatabase;
	}

	static std::string configsPath() { std::unique_lock<std::mutex> lock(sPathsMutex); return sConfigsPath; }
	static std::string biosPath() { std::unique_lock<std::mutex> lock(sPathsMutex); return sBiosPath; }

	static std::string statePath()
	{
		{
			std::unique_lock<std::mutex> lock(sPathsMutex);
			if (!sStatePath.empty())
				return sStatePath;
		}
		return getConfigDirectory() + "/saves/sigil";
	}


	static std::map<std::string, std::string> readSettings(const std::string& path)
	{
		std::map<std::string, std::string> values;
		std::ifstream file(path);
		std::string line;
		while (std::getline(file, line))
		{
			line = Utils::String::trim(line);
			if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[')
				continue;

			auto eq = line.find('=');
			if (eq == std::string::npos)
				continue;

			std::string key = Utils::String::trim(line.substr(0, eq));
			std::string value = Utils::String::trim(line.substr(eq + 1));
			if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
				value = value.substr(1, value.size() - 2);

			if (!key.empty() && values.find(key) == values.cend())
				values[key] = value;
		}
		return values;
	}

	static std::string coreOptionsFile() { return configsPath() + "/retroarch/cores/retroarch-core-options.cfg"; }

	static std::vector<std::pair<std::string, std::string>> rowOptions(const std::string& layout, const std::string& platform, const std::string& settingsFile)
	{
		std::vector<std::pair<std::string, std::string>> options;

		sigil_layout_info* rows = nullptr;
		size_t count = 0;
		if (sigil_layouts(platform.c_str(), &rows, &count) != SIGIL_OK)
			return options;

		std::map<std::string, std::string> settings;
		if (!settingsFile.empty())
			settings = readSettings(settingsFile);

		for (size_t i = 0; i < count; i++)
		{
			if (layout != rows[i].id)
				continue;

			for (size_t o = 0; o < rows[i].option_count; o++)
			{
				auto it = settings.find(rows[i].options[o].key);
				if (it != settings.cend() && !it->second.empty())
					options.push_back(std::make_pair(std::string(rows[i].options[o].key), it->second));
			}
			break;
		}

		sigil_layouts_free(rows);
		return options;
	}


	SigilTarget RommSigil::target(const std::string& system, const std::string& emulator, const std::string& core,
		const std::string& romPath, const std::string& savesPath)
	{
		SigilTarget t;

#ifndef BATOCERA
		(void)system; (void)emulator; (void)core; (void)romPath; (void)savesPath;
		return t;
#else
		static const std::map<std::string, std::string> platforms =
		{
			{ "gb", "gb" }, { "gbc", "gbc" }, { "sgb", "gb" }, { "gba", "gba" }, { "n64", "n64" }, { "nds", "nds" },
			{ "megadrive", "genesis" }, { "megadrive-msu", "genesis" }, { "sega32x", "32x" }, { "mastersystem", "sms" }, { "gamegear", "gamegear" },
			{ "megacd", "segacd" }, { "psx", "psx" }, { "ps2", "ps2" }, { "saturn", "saturn" }, { "dreamcast", "dreamcast" }, { "gamecube", "gamecube" },
			{ "psp", "psp" }, { "ps3", "ps3" }, { "wii", "wii" }, { "3ds", "3ds" }, { "wiiu", "wiiu" }, { "psvita", "psvita" },
			{ "xbox360", "xbox360" }, { "switch", "switch" },
		};

		auto platform = platforms.find(system);
		if (platform == platforms.cend())
			return t;

		static const std::set<std::string> idPlatforms = { "psx", "ps2", "saturn", "dreamcast", "gamecube", "segacd", "psp", "ps3",
			"wii", "3ds", "wiiu", "psvita", "xbox360", "switch" };
		const bool ids = idPlatforms.count(platform->second) > 0;

		std::string layout;
		std::string root = Utils::FileSystem::combine(savesPath, system);
		std::string settingsFile;

		if (emulator == "libretro")
		{
			settingsFile = coreOptionsFile();

			static const std::map<std::string, std::string> renamed =
			{
				{ "vba-m", "vbam" }, { "genesisplusgx", "genesis_plus_gx" }, { "genesisplusgx-wide", "genesis_plus_gx" },
				{ "genesisplusgx-expanded", "genesis_plus_gx" }, { "mupen64plus-next", "mupen64plus_next" }, { "beetle-saturn", "mednafen_saturn" },
			};

			auto it = renamed.find(core);
			layout = it != renamed.cend() ? it->second : core;

			if (core == "mednafen_psx")
			{
				bool software = false;
				for (auto& setting : readSettings(settingsFile))
				{
					if (Utils::String::startsWith(setting.first, "beetle_psx_hw_"))
					{
						software = false;
						break;
					}
					if (Utils::String::startsWith(setting.first, "beetle_psx_"))
						software = true;
				}
				layout = software ? "mednafen_psx" : "mednafen_psx_hw";
			}

			static const std::map<std::string, std::set<std::string>> cardCores =
			{
				{ "psx", { "mednafen_psx_hw", "mednafen_psx", "pcsx_rearmed", "swanstation" } },
				{ "ps2", { "pcsx2" } },
				{ "saturn", { "mednafen_saturn", "kronos", "yabasanshiro" } },
				{ "dreamcast", { "flycast" } },
				{ "segacd", { "genesis_plus_gx" } },
				{ "psp", { "ppsspp" } },
			};

			if (ids)
			{
				auto allowed = cardCores.find(platform->second);
				if (allowed == cardCores.cend() || allowed->second.count(layout) == 0)
					return t;
			}

			if (layout == "pcsx2")
				root = Utils::FileSystem::combine(biosPath(), "pcsx2/memcards");
		}
		else if (emulator == "rpcs3" && platform->second == "ps3")
		{
			layout = "rpcs3";
			root = Utils::FileSystem::combine(savesPath, "ps3/rpcs3");

			// PSN squashfs: batocera-launch's overlay
			std::string upper = Utils::FileSystem::combine(savesPath, "ps3/" + Utils::FileSystem::getStem(romPath) + "/upper");
			if (Utils::String::toLower(Utils::FileSystem::getExtension(romPath)) == ".squashfs" && Utils::FileSystem::isDirectory(upper + "/dev_hdd0"))
				root = upper;
		}
		else if (emulator == "mupen64plus" && platform->second == "n64")
		{
			layout = "mupen64plus_standalone";
			root = Utils::FileSystem::combine(savesPath, "n64");
		}
		else if (emulator == "melonds" && platform->second == "nds")
		{
			layout = "melonds";
			root = Utils::FileSystem::combine(savesPath, "nds");
		}
		else if (emulator == "pcsx2" && platform->second == "ps2")
		{
			layout = "pcsx2_standalone";
			root = Utils::FileSystem::combine(savesPath, "ps2");
			t.folders["memcards"] = Utils::FileSystem::combine(savesPath, "ps2/pcsx2");
			settingsFile = configsPath() + "/PCSX2/inis/PCSX2.ini";
		}
		else if (emulator == "ppsspp" && platform->second == "psp")
			layout = "ppsspp_standalone";
		else if (emulator == "azahar" && platform->second == "3ds")
		{
			layout = "azahar";
			root = Utils::FileSystem::combine(savesPath, "3ds/azahar-emu");
		}
		else if (emulator == "cemu" && platform->second == "wiiu")
		{
			layout = "cemu";
			root = Utils::FileSystem::combine(savesPath, "wiiu");
			t.folders["mlc01"] = root; // mlc_path
		}
		else if (emulator == "vita3k" && platform->second == "psvita")
		{
			layout = "vita3k";
			root = Utils::FileSystem::combine(savesPath, "psvita");
		}
		else if (Utils::String::startsWith(emulator, "xenia") && platform->second == "xbox360")
		{
			layout = emulator == "xenia-edge" ? "xenia_edge" : "xenia_canary";
			root = Utils::FileSystem::combine(savesPath, "xbox360");
			t.folders["content"] = root; // content_root

			// The profile signed in at boot: the first slot holding one (all zeros: none)
			std::string bottles = Utils::FileSystem::getParent(configsPath()) + "/wine-bottles/xbox360";
			std::string config = emulator == "xenia-edge" ? configsPath() + "/Xenia/xenia-edge.config.toml" :
				core == "xenia-canary" ? bottles + "/xenia-canary/xenia-canary.config.toml" : bottles + "/xenia/xenia.config.toml";

			std::map<int, std::string> slots;
			std::ifstream file(config);
			std::string line;
			while (std::getline(file, line))
			{
				line = Utils::String::trim(line);
				if (!Utils::String::startsWith(line, "logged_profile_slot_") || line.size() < 21 || line[20] < '0' || line[20] > '3')
					continue;

				size_t eq = line.find('=');
				if (eq == std::string::npos || Utils::String::trim(line.substr(0, eq)) != "logged_profile_slot_" + std::string(1, line[20]) + "_xuid")
					continue;

				std::string value = Utils::String::trim(line.substr(eq + 1));
				value = Utils::String::trim(value.substr(0, value.find('#')));
				value = Utils::String::toUpper(Utils::String::replace(Utils::String::replace(value, "\"", ""), "'", ""));
				if (value.size() == 16 && value != "0000000000000000")
					slots[line[20] - '0'] = value;
			}

			if (!slots.empty())
				t.profile = slots.cbegin()->second;
		}
		else if (platform->second == "switch" && (Utils::String::startsWith(emulator, "eden") || Utils::String::startsWith(emulator, "citron")))
		{
			// The switch add-on (switch.batocera.pro): one folder for both
			layout = Utils::String::startsWith(emulator, "eden") ? "eden" : "citron";
			root = Utils::FileSystem::combine(configsPath(), "yuzu");
		}
		else if (platform->second == "switch" && Utils::String::startsWith(emulator, "ryujinx"))
		{
			layout = "ryujinx";
			root = Utils::FileSystem::combine(configsPath(), "Ryujinx");
		}
		else if (emulator == "dolphin" && platform->second == "wii")
		{
			layout = "dolphin_standalone";
			root = Utils::FileSystem::combine(savesPath, "dolphin-emu");
			settingsFile = configsPath() + "/dolphin-emu/Dolphin.ini";
		}
		else if (emulator == "dolphin" && platform->second == "gamecube")
		{
			layout = "dolphin_standalone";
			root = Utils::FileSystem::combine(savesPath, "dolphin-emu");
			settingsFile = configsPath() + "/dolphin-emu/Dolphin.ini";
		}
		else if (emulator == "flycast" && platform->second == "dreamcast")
		{
			layout = "flycast_standalone";
			root = Utils::FileSystem::combine(savesPath, "dreamcast/flycast");
			settingsFile = configsPath() + "/flycast/emu.cfg";
		}

		if (layout.empty())
			return t;

		t.layout = layout;
		t.platform = platform->second;
		t.root = root;
		t.romPath = romPath;
		t.ids = ids;
		t.options = rowOptions(layout, t.platform, settingsFile);

		// Values batocera-launch sets at every launch, before which the emulator's own file may not exist
		auto force = [&t](const std::string& key, const std::string& value)
		{
			auto it = std::find_if(t.options.begin(), t.options.end(), [&key](const std::pair<std::string, std::string>& o) { return o.first == key; });
			if (it != t.options.end())
				it->second = value;
			else
				t.options.push_back(std::make_pair(key, value));
		};

		if (layout == "flycast") // cores/flycast.py: per game VMUs in the save folder
			force("reicast_per_content_vmus", "All VMUs");
		else if (layout == "flycast_standalone") // flycast_per_game_vmu, off by default
		{
			std::string game = system + "[\"" + Utils::String::replace(Utils::String::replace(Utils::FileSystem::getFileName(romPath), "=", ""), "#", "") + "\"]";
			std::string value;
			for (auto& scope : { game, system, std::string("global") })
				if (value.empty() || value == "auto")
					value = SystemConf::getInstance()->get(scope + ".flycast_per_game_vmu");

			value = Utils::String::toLower(value);
			force("PerGameVmu", value == "1" || value == "true" || value == "yes" || value == "on" ? "yes" : "no");
		}

		return t;
#endif
	}

	std::string RommSigil::absolutePath(const SigilTarget& target, const std::string& relative)
	{
		auto slash = relative.find('/');
		std::string first = relative.substr(0, slash);
		auto folder = target.folders.find(first);
		if (folder != target.folders.cend())
			return slash == std::string::npos ? folder->second : Utils::FileSystem::combine(folder->second, relative.substr(slash + 1));

		return Utils::FileSystem::combine(target.root, relative);
	}


	struct Identified
	{
		bool ok = false;
		sigil_result result;
		std::vector<std::string> ids;
	};

	static void addIds(const sigil_result& r, std::vector<std::string>& ids)
	{
		for (const char* id : { r.title_id, r.raw_serial })
			if (id[0] != 0 && std::find(ids.cbegin(), ids.cend(), std::string(id)) == ids.cend())
				ids.push_back(id);
	}

	// SYSTEM.CNF sits in the first sectors
	static std::string gunzipHead(const std::string& path)
	{
		gzFile in = gzopen(path.c_str(), "rb");
		if (in == nullptr)
			return "";

		Utils::FileSystem::createDirectory(Utils::FileSystem::getTempPath());
		std::string out = Utils::FileSystem::combine(Utils::FileSystem::getTempPath(), "sigil-" + MD5(path).hexdigest() + ".iso");
		std::ofstream file(out, std::ios::binary);
		std::vector<char> buffer(1024 * 1024);
		long long left = 32LL * 1024 * 1024;
		int n = 0;
		while (left > 0 && file && (n = gzread(in, buffer.data(), (unsigned)std::min<long long>(left, buffer.size()))) > 0)
		{
			file.write(buffer.data(), n);
			left -= n;
		}
		gzclose(in);
		file.close();

		if (left == 32LL * 1024 * 1024)
		{
			Utils::FileSystem::removeFile(out);
			return "";
		}
		return out;
	}

	// The switch add-on's keys, for cards whose tickets name no game
	static std::string switchKeys()
	{
		for (auto& file : { Utils::FileSystem::combine(biosPath(), "switch/keys/prod.keys"), Utils::FileSystem::combine(configsPath(), "Ryujinx/system/prod.keys") })
			if (Utils::FileSystem::exists(file))
				return file;

		return "";
	}

	static Identified identify(const std::string& path, const std::string& platform)
	{
		static std::mutex mutex;
		static std::map<std::string, std::pair<std::string, Identified>> cache;

		std::string key = std::to_string(Utils::FileSystem::getFileSize(path)) + ":" + std::to_string(Utils::FileSystem::getFileModificationDate(path).getTime());
		{
			std::unique_lock<std::mutex> lock(mutex);
			auto it = cache.find(path);
			if (it != cache.cend() && it->second.first == key)
				return it->second.second;
		}

		Identified id;
		memset(&id.result, 0, sizeof(id.result));
		sigil_platform hint = sigil_platform_from_slug(platform.c_str());

		// PSN games installed into RPCS3: the file holds the title id
		if (Utils::String::toLower(Utils::FileSystem::getExtension(path)) == ".psn")
		{
			std::string titleId = Utils::String::trim(Utils::FileSystem::readAllText(path));
			if (!titleId.empty())
				id.ids.push_back(titleId);

			std::unique_lock<std::mutex> lock(mutex);
			cache[path] = std::make_pair(key, id);
			return id;
		}

		std::vector<std::string> discs;
		if (Utils::String::toLower(Utils::FileSystem::getExtension(path)) == ".m3u")
		{
			std::ifstream file(path);
			std::string line;
			while (std::getline(file, line))
			{
				line = Utils::String::trim(line);
				if (!line.empty() && line[0] != '#')
					discs.push_back(Utils::FileSystem::resolveRelativePath(line, Utils::FileSystem::getParent(path), true));
			}
		}
		else
			discs.push_back(path);

		for (auto& disc : discs)
		{
			sigil_result r;
			memset(&r, 0, sizeof(r));

			std::string unpacked;
			if (Utils::String::toLower(Utils::FileSystem::getExtension(disc)) == ".gz")
				unpacked = gunzipHead(disc);

			std::string keys = hint == SIGIL_PLATFORM_SWITCH ? switchKeys() : "";
			sigil_support support = { SIGIL_SUPPORT_V1, nullptr, keys.c_str(), nullptr, 0 };
			sigil_options options = { SIGIL_OPTIONS_V1, &support, SIGIL_FLAG_FILENAME_FALLBACK };

			int rc = sigil_extract_from_path((unpacked.empty() ? disc : unpacked).c_str(), hint, keys.empty() ? nullptr : &options, &r);
			if (rc != SIGIL_OK && !keys.empty()) // keys too old for this dump: its tickets may still name it
				rc = sigil_extract_from_path(disc.c_str(), hint, nullptr, &r);
			if (!unpacked.empty())
				Utils::FileSystem::removeFile(unpacked);
			if (rc != SIGIL_OK)
				continue;

			if (!id.ok)
			{
				id.result = r;
				id.ok = true;
			}
			addIds(r, id.ids);
		}

		std::unique_lock<std::mutex> lock(mutex);
		cache[path] = std::make_pair(key, id);
		return id;
	}

	// RomM's id through sigil's file-name rule, which gives the save_id
	static Identified fromTitleId(const std::string& titleId, const std::string& platform, const std::string& romPath)
	{
		Identified id;
		memset(&id.result, 0, sizeof(id.result));

		std::string ext = Utils::FileSystem::getExtension(romPath);
		std::string dir = Utils::FileSystem::combine(Utils::FileSystem::getTempPath(), "sigil-ids");
		std::string file = dir + "/[" + titleId + "]" + (ext.empty() ? ".iso" : ext);
		Utils::FileSystem::createDirectory(dir);
		if (!writeBinaryFile(file, ""))
			return id;

		if (sigil_extract_from_path(file.c_str(), sigil_platform_from_slug(platform.c_str()), nullptr, &id.result) == SIGIL_OK)
		{
			id.ok = true;
			addIds(id.result, id.ids);
		}

		Utils::FileSystem::removeFile(file);
		return id;
	}

	std::vector<std::string> RommSigil::gameIds(const std::string& romPath, const std::string& platform)
	{
		return identify(romPath, platform).ids;
	}


	static bool ownFile(const std::string& name)
	{
		return name.find(".sync-conflict-") != std::string::npos || Utils::String::endsWith(name, ".tmp") ||
			Utils::String::endsWith(name, ".romm-part") || Utils::String::endsWith(name, ".romm-save");
	}

	static void listFolder(const std::string& folder, const std::string& prefix, bool recursive, std::set<std::string>& listing)
	{
		if (!Utils::FileSystem::isDirectory(folder))
			return;

		for (auto& file : Utils::FileSystem::getDirContent(folder, recursive, true))
		{
			if (Utils::FileSystem::isDirectory(file) || ownFile(Utils::FileSystem::getFileName(file)))
				continue;

			std::string relative = Utils::FileSystem::createRelativePath(file, folder, false);
			if (Utils::String::startsWith(relative, "./"))
				relative = relative.substr(2);

			listing.insert(prefix.empty() ? relative : prefix + "/" + relative);
		}
	}

	static std::vector<std::string> listRoot(const SigilTarget& target)
	{
		std::set<std::string> listing;
		listFolder(target.root, "", false, listing);

		const char* subdirs[32];
		size_t count = sigil_save_layout_subdirs(target.layout.c_str(), subdirs, 32);
		std::set<std::string> listed;
		for (size_t i = 0; i < count; i++)
		{
			std::string subdir = subdirs[i];
			if (listed.insert(subdir).second)
				listFolder(RommSigil::absolutePath(target, subdir), subdir, true, listing);
		}

		for (auto& folder : target.folders)
		{
			bool covered = std::any_of(listed.cbegin(), listed.cend(), [&](const std::string& d) { return d == folder.first || Utils::String::startsWith(d, folder.first + "/"); });
			if (!covered)
				listFolder(folder.second, folder.first, true, listing);
		}

		return std::vector<std::string>(listing.cbegin(), listing.cend());
	}

	// The emulator's signed-in or first user, when several exist
	static const char* defaultProfile(const SigilTarget& target)
	{
		if (!target.profile.empty()) return target.profile.c_str();

		const std::string& layout = target.layout;
		if (layout == "rpcs3") return "00000001";
		if (layout == "cemu") return "80000001";
		if (layout == "vita3k") return "00";
		if (layout == "ryujinx") return "00000000000000010000000000000000";
		return nullptr;
	}

	static sigil_io* openMember(void* ctx, const char* relative)
	{
		const SigilTarget* target = (const SigilTarget*)ctx;
		return sigil_io_open_file(RommSigil::absolutePath(*target, relative).c_str());
	}

	static int writeMember(void* ctx, const char* relative, const uint8_t* data, size_t len)
	{
		const SigilTarget* target = (const SigilTarget*)ctx;
		std::string path = RommSigil::absolutePath(*target, relative);
		Utils::FileSystem::createDirectory(Utils::FileSystem::getParent(path));
		return writeBinaryFile(path, std::string((const char*)data, len)) ? 0 : -1;
	}

	static int removeMember(void* ctx, const char* relative)
	{
		const SigilTarget* target = (const SigilTarget*)ctx;
		std::string name = relative;
		bool folder = Utils::String::endsWith(name, "/");
		std::string path = RommSigil::absolutePath(*target, folder ? name.substr(0, name.size() - 1) : name);

		if (folder)
		{
			Utils::FileSystem::deleteDirectoryFiles(path, true);
			return Utils::FileSystem::exists(path) ? -1 : 0;
		}

		return Utils::FileSystem::removeFile(path) || !Utils::FileSystem::exists(path) ? 0 : -1;
	}

	static std::string stateFile(const SigilTarget& target)
	{
		return statePath() + "/" + MD5(target.romPath + "|" + target.layout).hexdigest() + ".state";
	}

	void RommSigil::keepState(const SigilTarget& target, const std::string& state)
	{
		if (!target.valid() || state.empty())
			return;

		Utils::FileSystem::createDirectory(statePath());
		writeBinaryFile(stateFile(target), state);
	}

	static std::string claimsFile(const SigilTarget& target)
	{
		return statePath() + "/" + MD5(target.romPath + "|" + target.layout).hexdigest() + ".claimed";
	}

	static std::vector<std::string> claims(const SigilTarget& target)
	{
		std::vector<std::string> names;
		for (auto& line : Utils::String::split(readBinaryFile(claimsFile(target)), '\n', true))
			if (!line.empty())
				names.push_back(line);

		return names;
	}

	void RommSigil::claim(const SigilTarget& target, const std::vector<std::string>& names)
	{
		if (!target.valid() || names.empty())
			return;

		std::vector<std::string> all = claims(target);
		for (auto& name : names)
			if (std::find(all.cbegin(), all.cend(), name) == all.cend())
				all.push_back(name);

		Utils::FileSystem::createDirectory(statePath());
		writeBinaryFile(claimsFile(target), Utils::String::join(all, "\n"));
	}

	static std::string failure(int rc, const sigil_sync_result* result)
	{
		std::string text = sigil_strerror(rc);
		if (result != nullptr && result->problem[0] != 0)
			text += std::string(": ") + Utils::String::replace(result->problem, "\n", ", ");
		return text;
	}

	struct Request
	{
		Identified id;
		std::vector<std::string> listing;
		std::vector<const char*> listingPtrs;
		std::vector<sigil_save_option> options;
		std::vector<const char*> ids;
		std::vector<std::string> claimed;
		std::vector<const char*> claimedPtrs;
		std::string state;
		sigil_sync_request req;
	};

	static void prepare(const SigilTarget& target, Request& r)
	{
		if (target.ids || target.platform == "gb" || target.platform == "gbc" || target.platform == "gba" || target.layout == "mupen64plus_standalone")
			r.id = identify(target.romPath, target.platform);

		r.listing = listRoot(target);
		for (auto& file : r.listing)
			r.listingPtrs.push_back(file.c_str());

		for (auto& option : target.options)
			r.options.push_back({ option.first.c_str(), option.second.c_str() });

		if (!target.titleId.empty() && !r.id.ok)
			r.id = fromTitleId(target.titleId, target.platform, target.romPath);

		if (!target.titleId.empty() && std::find(r.id.ids.cbegin(), r.id.ids.cend(), target.titleId) == r.id.ids.cend())
			r.id.ids.push_back(target.titleId);

		for (auto& id : r.id.ids)
			r.ids.push_back(id.c_str());

		r.state = target.sessionState.empty() ? readBinaryFile(stateFile(target)) : target.sessionState;

		r.claimed = claims(target);
		for (auto& name : r.claimed)
			r.claimedPtrs.push_back(name.c_str());

		memset(&r.req, 0, sizeof(r.req));
		r.req.struct_version = SIGIL_SYNC_REQUEST_V5;
		r.req.save.struct_version = SIGIL_SAVE_REQUEST_V1;
		r.req.save.layout = target.layout.c_str();
		r.req.save.platform = target.platform.c_str();
		r.req.save.content_path = target.romPath.c_str();
		r.req.save.result = r.id.ok ? &r.id.result : nullptr;
		r.req.save.options = r.options.empty() ? nullptr : r.options.data();
		r.req.save.option_count = r.options.size();
		static const char* const noFiles[1] = { nullptr };
		r.req.save.listing = r.listingPtrs.empty() ? noFiles : r.listingPtrs.data(); // sigil refuses a null listing
		r.req.save.listing_count = r.listingPtrs.size();
		r.req.save.open = openMember;
		r.req.save.open_ctx = (void*)&target;
		r.req.save.root_path = target.root.c_str();
		r.req.game_ids = r.ids.empty() ? nullptr : r.ids.data();
		r.req.game_id_count = r.ids.size();
		r.req.state = r.state.empty() ? nullptr : (const uint8_t*)r.state.data();
		r.req.state_len = r.state.size();
		r.req.claimed = r.claimedPtrs.empty() ? nullptr : r.claimedPtrs.data();
		r.req.claimed_count = r.claimedPtrs.size();
		r.req.unit_name = target.unitName.empty() ? nullptr : target.unitName.c_str();
	}

	static std::vector<std::string> unitFiles(const SigilTarget& target, Request& r)
	{
		std::vector<std::string> files;
		sigil_save_unit* unit = nullptr;
		if (sigil_save_resolve(&r.req.save, &unit) != SIGIL_OK || unit == nullptr)
			return files;

		for (size_t i = 0; i < unit->member_count; i++)
			if (unit->members[i].present)
				files.push_back(RommSigil::absolutePath(target, unit->members[i].path));

		for (size_t i = 0; i < unit->unkeyed_count; i++)
			files.push_back(RommSigil::absolutePath(target, unit->unkeyed[i]));

		sigil_save_unit_free(unit);

		std::sort(files.begin(), files.end());
		files.erase(std::unique(files.begin(), files.end()), files.end());
		files.erase(std::remove_if(files.begin(), files.end(), [](const std::string& f) { return !Utils::FileSystem::isRegularFile(f); }), files.end());
		return files;
	}

	SigilUnit RommSigil::collect(const SigilTarget& target)
	{
		SigilUnit u;
		if (!target.valid())
			return u;

		Request r;
		prepare(target, r);

		if (target.ids && r.ids.empty())
		{
			static std::mutex mutex;
			static std::set<std::string> warned;
			std::unique_lock<std::mutex> lock(mutex);
			if (warned.insert(target.romPath).second)
				LOG(LogWarning) << "RomM: no game id read from " << target.romPath << ", its saves may not be found";
		}

		sigil_sync_result* result = nullptr;
		int rc = sigil_collect(&r.req, &result);
		if (rc == SIGIL_ERR_AMBIGUOUS && defaultProfile(target) != nullptr)
		{
			sigil_sync_result_free(result);
			result = nullptr;
			r.req.save.profile = defaultProfile(target);
			rc = sigil_collect(&r.req, &result);
		}

		// No id: no save found, the states still sync
		if (rc == SIGIL_ERR_INVALID_ARG && target.ids && r.ids.empty())
		{
			sigil_sync_result_free(result);
			u.ok = true;
			return u;
		}

		if (rc != SIGIL_OK)
		{
			u.error = failure(rc, result);
			sigil_sync_result_free(result);
			return u;
		}

		u.ok = true;
		if (result->data != nullptr && result->len > 0)
		{
			u.bytes.assign((const char*)result->data, result->len);
			u.artifact = result->artifact;
			u.shape = result->shape == SIGIL_SAVE_SHAPE_SINGLE ? "SINGLE" : result->shape == SIGIL_SAVE_SHAPE_FOLDER ? "FOLDER" : "MULTI";
			u.contentHash = Utils::String::toLower(result->content_hash);
			u.identityHash = Utils::String::toLower(result->identity_hash);
			u.files = unitFiles(target, r);
		}

		if (result->state != nullptr)
			u.state.assign((const char*)result->state, result->state_len);

		for (size_t i = 0; i < result->unowned_count; i++)
			u.unowned.push_back(result->unowned[i]);
		u.unownedChanged = result->unowned_changed;
		if (result->restore_again)
			LOG(LogWarning) << "RomM: the save restored for " << target.romPath << " was overwritten by the emulator";

		sigil_sync_result_free(result);
		return u;
	}

	// mupen64plus's get_save_filename(): {GoodName[:32]}-{MD5[:8]}
	static std::string mupenSaveName(const sigil_result& rom)
	{
		std::string md5 = Utils::String::toUpper(rom.n64_md5);
		if (md5.size() < 8)
			return "";

		std::string database;
		{
			std::unique_lock<std::mutex> lock(sPathsMutex);
			database = sMupenDatabase;
		}

		std::map<std::string, std::pair<std::string, std::string>> entries;
		std::ifstream file(database);
		std::string line, section;
		while (std::getline(file, line))
		{
			line = Utils::String::trim(line);
			if (line.size() > 2 && line.front() == '[' && line.back() == ']')
				section = Utils::String::toUpper(line.substr(1, line.size() - 2));
			else if (Utils::String::startsWith(line, "GoodName="))
				entries[section].first = line.substr(9);
			else if (Utils::String::startsWith(line, "RefMD5="))
				entries[section].second = Utils::String::toUpper(line.substr(7));
		}

		std::string name;
		auto it = entries.find(md5);
		if (it != entries.cend())
		{
			name = it->second.first;
			if (name.empty() && entries.count(it->second.second))
				name = entries[it->second.second].first;
		}

		if (!name.empty())
			name = name.substr(0, 32) + "-" + md5.substr(0, 8);
		else if (rom.n64_header[0] != 0)
			name = std::string(rom.n64_header) + "-" + md5.substr(0, 8);
		else
			name = "unknown-" + md5.substr(0, 8);

		for (auto& c : name)
			if (strchr(":<>\"/\\|?*", c) != nullptr)
				c = '_';

		return name;
	}

	static int restoreOnce(const SigilTarget& target, const std::string& unit, Request& r, sigil_sync_result** result)
	{
		prepare(target, r);
		r.req.overwrite_local = 1;
		r.req.write = writeMember;
		r.req.remove = removeMember;
		r.req.write_ctx = (void*)&target;
		int rc = sigil_restore(&r.req, (const uint8_t*)unit.data(), unit.size(), result);
		if (rc == SIGIL_ERR_AMBIGUOUS && defaultProfile(target) != nullptr)
		{
			sigil_sync_result_free(*result);
			*result = nullptr;
			r.req.save.profile = defaultProfile(target);
			rc = sigil_restore(&r.req, (const uint8_t*)unit.data(), unit.size(), result);
		}
		return rc;
	}

	bool RommSigil::restore(const SigilTarget& target, const std::string& unit, std::string& error)
	{
		if (!target.valid())
			return false;

		Utils::FileSystem::createDirectory(target.root);

		// RPCS3 not run here yet: its default user, as RPCS3 creates it
		std::string home = Utils::FileSystem::combine(target.root, "dev_hdd0/home");
		if (target.layout == "rpcs3" && Utils::FileSystem::getDirContent(home).empty())
		{
			Utils::FileSystem::createDirectory(home + "/00000001");
			writeBinaryFile(home + "/00000001/localusername", "User");
		}

		// Cemu not run here yet: an account 80000001 to restore into. Cemu finds it incomplete and
		// writes its default account 80000001 over it (Account::RefreshAccounts), keeping the save
		std::string accounts = absolutePath(target, "mlc01/usr/save/system/act");
		if (target.layout == "cemu" && Utils::FileSystem::getDirContent(accounts).empty())
		{
			Utils::FileSystem::createDirectory(accounts + "/80000001");
			writeBinaryFile(accounts + "/80000001/account.dat", "AccountInstance_20120705\nPersistentId=80000001\n");
		}

		Request r;
		sigil_sync_result* result = nullptr;
		int rc = restoreOnce(target, unit, r, &result);

		// No file yet for mupen64plus: sigil needs one to name the save
		if (rc == SIGIL_ERR_NO_TARGET && target.layout == "mupen64plus_standalone" && r.id.ok)
		{
			std::string name = mupenSaveName(r.id.result);
			std::string placeholder = name.empty() ? "" : Utils::FileSystem::combine(target.root, name + ".eep");
			if (!placeholder.empty() && !Utils::FileSystem::exists(placeholder) && writeBinaryFile(placeholder, ""))
			{
				sigil_sync_result_free(result);
				result = nullptr;

				Request again;
				rc = restoreOnce(target, unit, again, &result);

				if (Utils::FileSystem::exists(placeholder) && Utils::FileSystem::getFileSize(placeholder) == 0)
					Utils::FileSystem::removeFile(placeholder);
			}
		}

		// A shared volume this game's state hasn't seen as it is (not synced here yet, or a conflict):
		// it's read now, other games' saves on it are kept as they are
		if (rc == SIGIL_ERR_UNCOLLECTED)
		{
			SigilUnit seen = collect(target);
			if (seen.ok && !seen.state.empty())
			{
				sigil_sync_result_free(result);
				result = nullptr;

				SigilTarget again = target;
				again.sessionState = seen.state;
				Request fresh;
				rc = restoreOnce(again, unit, fresh, &result);
			}
		}

		if (rc != SIGIL_OK)
		{
			error = failure(rc, result);
			if (rc == SIGIL_ERR_NO_TARGET && target.layout.find("xenia") == 0)
				error += " (no Xenia profile yet: start the game once to create one)";
			sigil_sync_result_free(result);
			return false;
		}

		if (result->state != nullptr && result->state_len > 0)
			keepState(target, std::string((const char*)result->state, result->state_len));

		sigil_sync_result_free(result);
		Utils::FileSystem::FileSystemCache::reset();
		return true;
	}
}
