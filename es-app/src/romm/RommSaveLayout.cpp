#include "romm/RommSaveLayout.h"

#include "FileData.h"
#include "Log.h"
#include "Paths.h"
#include "SaveStateConfigFile.h"
#include "SystemData.h"
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"
#include "utils/ZipFile.h"
#include "utils/md5.h"

#include <zlib.h>
#include <zstd.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>

// libretro-common, built in libcheevos
extern "C" bool rzipstream_read_file(const char* path, void** buf, int64_t* len);

namespace Romm
{
	// Saves named after the rom, by emulator (states: es_savestates.cfg)
#ifdef BATOCERA
	struct SaveRule
	{
		const char* emulator;
		const char* core;                       // nullptr: any
		const char* folder;                     // under the saves path
		std::vector<std::string> extensions;    // <rom stem><ext>
		bool folderSave;                        // <folder>/<rom stem>/
		const char* hiscores;                   // MAME's hiscore plugin: <hiscores>/<rom stem>.hi
	};

	static const std::vector<SaveRule>& saveRules()
	{
		static const std::vector<SaveRule> rules =
		{
			// RetroArch: /userdata/saves/<system>
			{ "libretro", "mame", "{{system}}/mame/nvram", { }, true, "mame/plugins/hiscore" },
			{ "libretro", nullptr, "{{system}}", { ".srm", ".sav", ".rtc", ".dsv", ".eep", ".sra", ".fla", ".mpk", ".mcr", ".brm", ".bkr", ".bcr", ".flash" }, false, nullptr },
			{ "melonds", nullptr, "nds", { ".sav" }, false, nullptr },
			{ "mame", nullptr, "mame/nvram", { }, true, "mame/plugins/hiscore" },
		};

		return rules;
	}

	void RommSaveLayout::applyRule(SaveLayout& layout, const std::string& system, const std::string& path, const std::string& savesPath)
	{
		for (auto& rule : saveRules())
		{
			if (layout.emulator != rule.emulator || (rule.core != nullptr && layout.core != rule.core))
				continue;

			layout.saveDir = Utils::FileSystem::combine(savesPath, Utils::String::replace(rule.folder, "{{system}}", system));
			layout.saveStem = Utils::FileSystem::getStem(path);
			layout.saveExtensions = rule.extensions;
			layout.saveIsFolder = rule.folderSave;
			if (rule.hiscores != nullptr)
				layout.saveExtras.push_back(std::make_pair("hiscore/" + layout.saveStem + ".hi", Utils::FileSystem::combine(Utils::FileSystem::combine(savesPath, rule.hiscores), layout.saveStem + ".hi")));
			break;
		}
	}
#endif

	// Utils::FileSystem reads text mode on Windows and drops a BOM
	std::string readBinaryFile(const std::string& path)
	{
#if defined(_WIN32)
		std::ifstream file(Utils::String::convertToWideString(path), std::ios::binary);
#else
		std::ifstream file(path, std::ios::binary);
#endif
		std::ostringstream data;
		data << file.rdbuf();
		return data.str();
	}

	bool writeBinaryFile(const std::string& path, const std::string& bytes)
	{
		std::string tmp = path + ".tmp";
		{
#if defined(_WIN32)
			std::ofstream file(Utils::String::convertToWideString(tmp), std::ios::binary | std::ios::trunc);
#else
			std::ofstream file(tmp, std::ios::binary | std::ios::trunc);
#endif
			if (!file)
				return false;

			file.write(bytes.data(), (std::streamsize)bytes.size());
			if (!file)
				return false;
		}

		return Utils::FileSystem::renameFile(tmp, path, true) && Utils::FileSystem::exists(path);
	}

	static std::string md5OfFile(const std::string& path)
	{
		return Utils::String::toLower(Utils::FileSystem::getFileMd5(path));
	}


	static uint16_t le16(const std::string& d, size_t at) { return (uint8_t)d[at] | ((uint8_t)d[at + 1] << 8); }
	static uint32_t le32(const std::string& d, size_t at) { return le16(d, at) | ((uint32_t)le16(d, at + 2) << 16); }

	struct ZipEntry { std::string name; uint16_t method = 0; uint16_t flags = 0; uint32_t size = 0, usize = 0; long long offset = 0; };

	static bool readZipDirectory(const std::string& d, std::vector<ZipEntry>& entries, long long& startDir)
	{
		if (d.size() < 22)
			return false;

		static const std::string eocdSig("PK\x05\x06", 4);
		size_t eocd = std::string::npos;
		if (d.compare(d.size() - 22, 4, eocdSig) == 0 && le16(d, d.size() - 2) == 0)
			eocd = d.size() - 22;
		else
		{
			size_t from = d.size() > 65535 + 22 ? d.size() - (65535 + 22) : 0;
			size_t at = d.rfind(eocdSig);
			if (at != std::string::npos && at >= from && at + 22 <= d.size())
				eocd = at;
		}

		if (eocd == std::string::npos)
			return false;

		if (eocd >= 20 && d.compare(eocd - 20, 4, std::string("PK\x06\x07", 4)) == 0)
			return false;

		uint16_t count = le16(d, eocd + 10);
		uint32_t cdSize = le32(d, eocd + 12), cdOffset = le32(d, eocd + 16);
		long long concat = (long long)eocd - cdSize - cdOffset;
		startDir = cdOffset + concat;

		size_t p = (size_t)startDir;
		for (uint16_t i = 0; i < count; i++)
		{
			if (startDir < 0 || p + 46 > d.size() || d.compare(p, 4, std::string("PK\x01\x02", 4)) != 0)
				return false;

			ZipEntry e;
			e.flags = le16(d, p + 8);
			e.method = le16(d, p + 10);
			e.size = le32(d, p + 20);
			e.usize = le32(d, p + 24);
			uint16_t nameLen = le16(d, p + 28), extraLen = le16(d, p + 30), commentLen = le16(d, p + 32);
			e.offset = (long long)le32(d, p + 42) + concat;
			if (p + 46 + nameLen > d.size())
				return false;

			e.name = d.substr(p + 46, nameLen);
			entries.push_back(e);
			p += 46 + nameLen + extraLen + commentLen;
		}
		return true;
	}

	static bool entryMd5(const std::string& d, const ZipEntry& e, std::string& md5)
	{
		if (e.offset < 0 || (size_t)e.offset + 30 > d.size() || d.compare((size_t)e.offset, 4, std::string("PK\x03\x04", 4)) != 0 || (e.flags & 1))
			return false;

		size_t data = (size_t)e.offset + 30 + le16(d, (size_t)e.offset + 26) + le16(d, (size_t)e.offset + 28);
		if (data + e.size > d.size())
			return false;

		MD5 sum;
		const unsigned char* in = (const unsigned char*)d.data() + data;
		std::vector<unsigned char> out(256 * 1024);

		if (e.method == 0)
			sum.update((const char*)in, e.size);
		else if (e.method == 8)
		{
			z_stream z;
			memset(&z, 0, sizeof(z));
			if (inflateInit2(&z, -15) != Z_OK)
				return false;
			z.next_in = (Bytef*)in;
			z.avail_in = e.size;
			int rc = Z_OK;
			while (rc == Z_OK)
			{
				z.next_out = out.data();
				z.avail_out = (uInt)out.size();
				rc = inflate(&z, Z_NO_FLUSH);
				sum.update((const char*)out.data(), out.size() - z.avail_out);
				if (rc == Z_BUF_ERROR && z.avail_in == 0)
					break;
			}
			inflateEnd(&z);
			if (rc != Z_STREAM_END)
				return false;
		}
		else if (e.method == 93)
		{
			ZSTD_DStream* z = ZSTD_createDStream();
			ZSTD_inBuffer input = { in, e.size, 0 };
			size_t rc = ZSTD_initDStream(z);
			while (!ZSTD_isError(rc) && input.pos < input.size)
			{
				ZSTD_outBuffer output = { out.data(), out.size(), 0 };
				rc = ZSTD_decompressStream(z, &output, &input);
				sum.update((const char*)out.data(), output.pos);
			}
			bool ended = !ZSTD_isError(rc) && rc == 0;
			ZSTD_freeDStream(z);
			if (!ended)
				return false;
		}
		else
			return false;

		md5 = sum.finalize().hexdigest();
		return true;
	}

	std::string RommSaveLayout::contentHash(const std::string& path)
	{
		std::string d = readBinaryFile(path);

		std::vector<ZipEntry> entries;
		long long startDir = 0;
		if (!readZipDirectory(d, entries, startDir))
			return MD5(d).hexdigest();

		long long first = entries.empty() ? startDir : entries[0].offset;
		for (auto& e : entries)
			first = std::min(first, e.offset);
		if (first != 0)
			return MD5(d).hexdigest();

		std::map<std::string, const ZipEntry*> byName;
		std::vector<std::string> names;
		unsigned long long total = 0;
		for (auto& e : entries)
		{
			bool ascii = std::all_of(e.name.cbegin(), e.name.cend(), [](char c) { return (unsigned char)c < 0x80; });
			if (!ascii && !(e.flags & 0x800))
			{
				LOG(LogWarning) << "RomM: " << path << " holds a name RomM reads as cp437, hashed as bytes";
				return MD5(d).hexdigest();
			}

			byName[e.name] = &e;
			if (!Utils::String::endsWith(e.name, "/"))
				names.push_back(e.name);
			total += e.usize;
		}
		std::sort(names.begin(), names.end());

		if (total > 512ULL * 1024 * 1024)
			LOG(LogWarning) << "RomM: " << path << " expands past what RomM hashes (512 MB), it will refuse it";

		std::string lines;
		for (auto& name : names)
		{
			std::string md5;
			if (!entryMd5(d, *byName[name], md5))
			{
				LOG(LogWarning) << "RomM: " << path << ": " << name << " not readable (method " << byName[name]->method << "), hashed as bytes";
				return MD5(d).hexdigest();
			}
			lines += (lines.empty() ? "" : "\n") + name + ":" + md5;
		}

		return MD5(lines).hexdigest();
	}

	// Other sync tools' leftovers
	static bool isForeignCopy(const std::string& fileName)
	{
		return fileName.find(".sync-conflict-") != std::string::npos || Utils::String::endsWith(fileName, ".tmp") || Utils::String::endsWith(fileName, ".romm-part");
	}

	std::string LocalSaveUnit::fingerprint(bool content) const
	{
		std::string text = "save:" + (content || saveIdentity.empty() ? saveHash : saveIdentity);
		for (auto& state : states)
			text += "|" + state.first + ":" + state.second.hash;

		return MD5(text).hexdigest();
	}

	std::string LocalSaveUnit::savePrint() const
	{
		return hasSave() ? MD5("save:" + (saveIdentity.empty() ? saveHash : saveIdentity)).hexdigest() : "";
	}

	// Standalone emulators named as a libretro core: their states can't go in the core's bank
	static const char* STANDALONE_BANK_SUFFIX = "_standalone";
	static bool isCoreName(const std::string& emulator)
	{
		static const std::set<std::string> names = { "azahar", "dolphin", "flycast", "mame", "melonds", "pcsx2", "ppsspp" };
		return names.count(emulator) > 0;
	}

	SaveLayout RommSaveLayout::forGame(FileData* game)
	{
		SaveLayout layout;

#ifndef BATOCERA
		// The rules above are Batocera's: none for RetroBat yet
		(void)game;
		return layout;
#else
		if (game == nullptr || game->getType() != GAME)
			return layout;

		FileData* source = game->getSourceFileData();
		SystemData* system = source->getSystem();
		if (system == nullptr)
			return layout;

		layout.emulator = source->getEmulator();
		layout.core = source->getCore();
		layout.bankCore = layout.emulator == "libretro" && !layout.core.empty() ? libretroCoreName(layout.core) : layout.emulator;
		if (layout.emulator == "libretro" && layout.bankCore != layout.core)
			layout.bankAlias = layout.core;
		else if (layout.emulator != "libretro" && isCoreName(layout.emulator))
			layout.bankCore += STANDALONE_BANK_SUFFIX;
		if (layout.bankCore.empty())
			return layout;

		const std::string path = source->getPath();
		const std::string savesPath = Paths::getSavesPath();

		applyRule(layout, system->getName(), path, savesPath);

		layout.sigil = RommSigil::target(system->getName(), layout.emulator, layout.core, path, savesPath);
		if (layout.sigil.valid() && layout.saveDir.empty())
		{
			layout.saveDir = layout.sigil.root;
			layout.saveStem = Utils::FileSystem::getStem(path);
		}

		// es_savestates.cfg: this emulator and core, else the emulator
		std::shared_ptr<SaveStateConfig> states;
		for (auto& conf : SaveStateConfigFile::getSaveStateConfigs(system))
			if (conf->emulator == layout.emulator && conf->core == layout.core)
				states = conf;

		if (states == nullptr)
			for (auto& conf : SaveStateConfigFile::getSaveStateConfigs(system))
				if (conf->emulator == layout.emulator && states == nullptr)
					states = conf;

		if (states != nullptr && !states->file.empty())
		{
			layout.states = states;
			layout.statesDir = states->getDirectory(system);
			layout.statesRomName = states->nofileextension ? Utils::FileSystem::getStem(path) : Utils::FileSystem::getFileName(path);
		}

		layout.valid = layout.hasSave() || layout.hasStates();
		return layout;
#endif
	}

	static std::string slotText(const std::string& pattern, const std::string& romName, const std::string& slot)
	{
		int n = Utils::String::toInteger(slot);
		std::string text = Utils::String::replace(pattern, "{{romfilename}}", romName);
		text = Utils::String::replace(text, "{{slot}}", n == 0 ? "" : std::to_string(n));
		text = Utils::String::replace(text, "{{slot0}}", std::to_string(n));
		text = Utils::String::replace(text, "{{slot00}}", Utils::String::padLeft(std::to_string(n), 2, '0'));
		text = Utils::String::replace(text, "{{slot2d}}", Utils::String::padLeft(std::to_string(n), 2, '0'));
		return text;
	}

	std::string RommSaveLayout::stateFile(const SaveLayout& layout, const std::string& slot)
	{
		if (!layout.hasStates())
			return "";

		std::string name = slot == "auto" ? slotText(layout.states->autosave_file, layout.statesRomName, "0") : slotText(layout.states->file, layout.statesRomName, slot);
		return name.empty() ? "" : Utils::FileSystem::combine(layout.statesDir, name);
	}

	std::string RommSaveLayout::libretroCoreName(const std::string& core)
	{
#ifdef BATOCERA
		// Batocera's renamed cores (other builds such as genesisplusgx-wide keep their name)
		static const std::map<std::string, std::string> renamed =
		{
			{ "genesisplusgx", "genesis_plus_gx" },
			{ "mupen64plus-next", "mupen64plus_next" },
			{ "pce", "mednafen_pce" },
			{ "pce_fast", "mednafen_pce_fast" },
			{ "pcfx", "mednafen_pcfx" },
			{ "vb", "mednafen_vb" },
			{ "beetle-saturn", "mednafen_saturn_hw" },
			{ "mame078plus", "mame2003_plus" },
			{ "imame4all", "mame2000" },
			{ "fbalpha", "fbalpha2012" },
			{ "pocketsnes", "snes9x2002" },
			{ "snes9x_next", "snes9x2010" },
			{ "vba-m", "vbam" },
			{ "bsnes_hd", "bsnes_hd_beta" },
		};

		auto it = renamed.find(core);
		return it == renamed.cend() ? core : it->second;
#else
		return core;
#endif
	}

	long long RommSaveLayout::stateCoreSize(const std::string& path)
	{
		void* buf = nullptr;
		int64_t len = 0;
		if (!rzipstream_read_file(path.c_str(), &buf, &len) || buf == nullptr)
			return -1;

		// Other states may vary in size
		const unsigned char* data = (const unsigned char*)buf;
		long long size = -1;
		if (len >= 16 && memcmp(data, "RASTATE", 7) == 0)
		{
			int64_t at = 8;
			while (at + 8 <= len)
			{
				uint32_t block = data[at + 4] | (data[at + 5] << 8) | (data[at + 6] << 16) | ((uint32_t)data[at + 7] << 24);
				if (memcmp(data + at, "MEM ", 4) == 0)
				{
					size = block;
					break;
				}
				if (memcmp(data + at, "END ", 4) == 0)
					break;
				at += 8 + ((block + 7) & ~(int64_t)7);
			}
		}

		free(buf);
		return size;
	}

	std::string RommSaveLayout::stateScreenshot(const SaveLayout& layout, const std::string& slot)
	{
		if (!layout.hasStates())
			return "";

		std::string pattern = slot == "auto" ? layout.states->autosave_image : layout.states->image;
		if (pattern.empty())
			return stateFile(layout, slot) + ".png";

		return Utils::FileSystem::combine(layout.statesDir, slotText(pattern, layout.statesRomName, slot));
	}

	// (name in the zip, file path)
	static std::vector<std::pair<std::string, std::string>> saveMembers(const SaveLayout& layout, const LocalSaveUnit& unit)
	{
		std::string root = layout.saveIsFolder ? Utils::FileSystem::combine(layout.saveDir, layout.saveStem) : layout.saveDir;
		std::vector<std::pair<std::string, std::string>> members;
		for (auto& file : unit.saveFiles)
		{
			auto extra = std::find_if(layout.saveExtras.cbegin(), layout.saveExtras.cend(), [&](const std::pair<std::string, std::string>& e) { return e.second == file; });
			if (extra != layout.saveExtras.cend())
			{
				members.push_back(std::make_pair(extra->first, file));
				continue;
			}

			std::string relative = Utils::FileSystem::createRelativePath(file, root, false);
			if (Utils::String::startsWith(relative, "./"))
				relative = relative.substr(2);

			members.push_back(std::make_pair(relative, file));
		}
		return members;
	}

	// RomM's hash of a zip: md5 of the "name:md5" lines of its files, sorted by name
	static std::string zipContentHash(std::vector<std::pair<std::string, std::string>> members)
	{
		std::sort(members.begin(), members.end());
		std::string lines;
		for (auto& member : members)
			lines += (lines.empty() ? "" : "\n") + member.first + ":" + md5OfFile(member.second);
		return MD5(lines).hexdigest();
	}

	LocalSaveUnit RommSaveLayout::readLocal(const SaveLayout& layout, bool rules)
	{
		LocalSaveUnit unit;

		if (layout.sigil.valid() && !rules)
		{
			SigilUnit s = RommSigil::collect(layout.sigil);
			if (!s.ok)
			{
				unit.saveError = s.error;
				LOG(LogWarning) << "RomM: save of " << layout.sigil.romPath << " not read (" << layout.sigil.layout << "): " << s.error;
			}
			else if (!s.bytes.empty())
			{
				unit.saveBytes = s.bytes;
				unit.saveArtifact = s.artifact;
				unit.saveShape = s.shape;
				unit.saveHash = s.contentHash;
				unit.saveIdentity = s.identityHash;
				unit.saveFiles = s.files;
			}

			unit.sigilState = s.state;
			unit.unowned = s.unowned;
			unit.unownedChanged = s.unownedChanged;
			if (!s.unowned.empty() && layout.sigil.sessionState.empty())
				LOG(LogInfo) << "RomM: " << Utils::String::join(s.unowned, ", ") << " beside " << layout.sigil.romPath << " belong to no known game, not sent";
		}
		else if (layout.hasSave() && (!layout.saveExtensions.empty() || layout.saveIsFolder))
		{
			for (auto& extra : layout.saveExtras)
				if (Utils::FileSystem::isRegularFile(extra.second) && Utils::FileSystem::getFileSize(extra.second) > 0)
					unit.saveFiles.push_back(extra.second);

			if (layout.saveIsFolder)
			{
				std::string folder = Utils::FileSystem::combine(layout.saveDir, layout.saveStem);
				if (Utils::FileSystem::isDirectory(folder))
					for (auto& file : Utils::FileSystem::getDirContent(folder, true))
						if (!Utils::FileSystem::isDirectory(file) && !isForeignCopy(Utils::FileSystem::getFileName(file)))
							unit.saveFiles.push_back(file);
			}
			else
			{
				for (auto& ext : layout.saveExtensions)
				{
					std::string file = Utils::FileSystem::combine(layout.saveDir, layout.saveStem + ext);
					if (Utils::FileSystem::isRegularFile(file) && Utils::FileSystem::getFileSize(file) > 0)
						unit.saveFiles.push_back(file);
				}
			}

			std::sort(unit.saveFiles.begin(), unit.saveFiles.end());

			if (unit.saveFiles.size() == 1 && !layout.saveIsFolder)
			{
				unit.saveShape = "SINGLE";
				unit.saveHash = contentHash(unit.saveFiles[0]);
			}
			else if (!unit.saveFiles.empty())
			{
				unit.saveShape = layout.saveIsFolder ? "FOLDER" : "MULTI";
				unit.saveHash = zipContentHash(saveMembers(layout, unit));
			}
		}

		if (layout.hasStates() && Utils::FileSystem::isDirectory(layout.statesDir))
		{
			for (auto& file : Utils::FileSystem::getDirectoryFiles(layout.statesDir))
			{
				if (file.hidden || file.directory)
					continue;

				std::string fileName = Utils::FileSystem::getFileName(file.path);
				if (isForeignCopy(fileName))
					continue;

				std::string rom;
				int slot = -1;
				std::string slotName;
				if (layout.states->matchSlotFile(fileName, rom, slot))
					slotName = std::to_string(slot);
				else if (layout.states->matchAutoFile(fileName, rom))
					slotName = "auto";
				else
					continue;

				if (rom != layout.statesRomName || Utils::FileSystem::getFileSize(file.path) <= 0)
					continue;

				LocalState state;
				state.slot = slotName;
				state.path = file.path;
				state.hash = contentHash(file.path);

				std::string screenshot = stateScreenshot(layout, slotName);
				if (Utils::FileSystem::exists(screenshot))
					state.screenshot = screenshot;
				else if (Utils::FileSystem::exists(file.path + ".png"))
					state.screenshot = file.path + ".png";

				unit.states[slotName] = state;
			}
		}

		return unit;
	}

	// --- Stored zip ------------------------------------------------------------------------

	static void put16(std::string& s, unsigned v) { s += (char)(v & 0xFF); s += (char)((v >> 8) & 0xFF); }
	static void put32(std::string& s, unsigned v) { put16(s, v & 0xFFFF); put16(s, (v >> 16) & 0xFFFF); }

	bool RommSaveLayout::writeZip(const std::vector<std::pair<std::string, std::string>>& members, std::string& bytes)
	{
		auto sorted = members;
		std::sort(sorted.begin(), sorted.end());

		std::string central;
		bytes.clear();

		// Fixed date: same files, same hash
		const unsigned dosTime = 0, dosDate = (0 << 9) | (1 << 5) | 1;

		for (auto& member : sorted)
		{
			std::string data = readBinaryFile(member.second);
			if (data.size() >= 0xFFFFFFFFULL)
				return false;

			unsigned crc = Utils::Zip::ZipFile::computeCRC(0, data.data(), data.size());
			unsigned offset = (unsigned)bytes.size();
			const std::string& name = member.first;

			put32(bytes, 0x04034b50); put16(bytes, 20); put16(bytes, 0x0800); put16(bytes, 0);
			put16(bytes, dosTime); put16(bytes, dosDate); put32(bytes, crc);
			put32(bytes, (unsigned)data.size()); put32(bytes, (unsigned)data.size());
			put16(bytes, (unsigned)name.size()); put16(bytes, 0);
			bytes += name;
			bytes += data;

			put32(central, 0x02014b50); put16(central, 20); put16(central, 20); put16(central, 0x0800); put16(central, 0);
			put16(central, dosTime); put16(central, dosDate); put32(central, crc);
			put32(central, (unsigned)data.size()); put32(central, (unsigned)data.size());
			put16(central, (unsigned)name.size()); put16(central, 0); put16(central, 0); put16(central, 0); put16(central, 0);
			put32(central, 0); put32(central, offset);
			central += name;
		}

		unsigned centralOffset = (unsigned)bytes.size();
		bytes += central;
		put32(bytes, 0x06054b50); put16(bytes, 0); put16(bytes, 0);
		put16(bytes, (unsigned)sorted.size()); put16(bytes, (unsigned)sorted.size());
		put32(bytes, (unsigned)central.size()); put32(bytes, centralOffset); put16(bytes, 0);
		return true;
	}

	bool RommSaveLayout::packSave(const SaveLayout& layout, const LocalSaveUnit& unit, std::string& bytes)
	{
		if (!unit.hasSave())
			return false;

		if (!unit.saveBytes.empty())
		{
			bytes = unit.saveBytes;
			return true;
		}

		if (unit.saveFiles.size() == 1 && !layout.saveIsFolder)
		{
			bytes = readBinaryFile(unit.saveFiles[0]);
			return true;
		}

		return writeZip(saveMembers(layout, unit), bytes);
	}

	// Never outside the target folder
	static bool safeMember(const std::string& name)
	{
		return !name.empty() && name[0] != '/' && name.find("..") == std::string::npos && name.find('\\') == std::string::npos;
	}

	bool RommSaveLayout::placeSave(const SaveLayout& layout, const std::string& downloaded, const std::string& shape, const std::string& serverFileName, std::string* error)
	{
		if (!layout.hasSave())
			return false;

		if (layout.sigil.valid())
		{
			std::string why;
			SigilTarget target = layout.sigil;
			target.unitName = serverFileName;
			if (RommSigil::restore(target, readBinaryFile(downloaded), why))
				return true;

			LOG(LogError) << "RomM: save of " << layout.sigil.romPath << " not written (" << layout.sigil.layout << "): " << why;
			if (error != nullptr)
				*error = why;
			return false;
		}

		Utils::FileSystem::createDirectory(layout.saveDir);

		if (shape == "SINGLE" || shape.empty())
		{
			std::string ext = Utils::String::toLower(Utils::FileSystem::getExtension(serverFileName));
			if (layout.saveIsFolder || std::find(layout.saveExtensions.cbegin(), layout.saveExtensions.cend(), ext) == layout.saveExtensions.cend())
				ext = layout.saveExtensions.empty() ? "" : layout.saveExtensions[0];

			if (ext.empty())
				return false;

			std::string target = Utils::FileSystem::combine(layout.saveDir, layout.saveStem + ext);
			Utils::FileSystem::removeFile(target);
			return Utils::FileSystem::renameFile(downloaded, target, true) && Utils::FileSystem::exists(target);
		}

		Utils::Zip::ZipFile zip;
		if (!zip.load(downloaded))
			return false;

		std::string root = layout.saveIsFolder ? Utils::FileSystem::combine(layout.saveDir, layout.saveStem) : layout.saveDir;
		Utils::FileSystem::createDirectory(root);

		for (auto& name : zip.namelist())
		{
			if (Utils::String::endsWith(name, "/") || !safeMember(name))
				continue;

			auto extra = std::find_if(layout.saveExtras.cbegin(), layout.saveExtras.cend(), [&](const std::pair<std::string, std::string>& e) { return e.first == name; });
			if (extra != layout.saveExtras.cend())
			{
				Utils::FileSystem::createDirectory(Utils::FileSystem::getParent(extra->second));
				if (!zip.extract(name, extra->second, true))
					return false;
				continue;
			}

			// Renamed after this rom
			std::string target = name;
			if (!layout.saveIsFolder)
			{
				std::string ext = Utils::String::toLower(Utils::FileSystem::getExtension(name));
				if (std::find(layout.saveExtensions.cbegin(), layout.saveExtensions.cend(), ext) == layout.saveExtensions.cend())
					continue;

				target = layout.saveStem + ext;
			}

			std::string full = Utils::FileSystem::combine(root, target);
			Utils::FileSystem::createDirectory(Utils::FileSystem::getParent(full));
			if (!zip.extract(name, full, true))
				return false;
		}

		return true;
	}

	void RommSaveLayout::backup(const SaveLayout& layout, const LocalSaveUnit& unit, const std::string& dir)
	{
		(void)layout;
		if (unit.empty())
			return;

		Utils::FileSystem::createDirectory(dir);

		std::vector<std::string> files = unit.saveFiles;
		for (auto& state : unit.states)
		{
			files.push_back(state.second.path);
			if (!state.second.screenshot.empty())
				files.push_back(state.second.screenshot);
		}

		for (auto& file : files)
			Utils::FileSystem::copyFile(file, Utils::FileSystem::combine(dir, Utils::FileSystem::getFileName(file)));

		if (!unit.saveBytes.empty() && !unit.saveArtifact.empty())
			writeBinaryFile(Utils::FileSystem::combine(dir, "unit-" + unit.saveArtifact), unit.saveBytes);
	}
}
