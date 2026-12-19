#include "streaming/MusicService.h"
#include "streaming/RestMusicService.h"

#include "HttpReq.h"
#include "Log.h"
#include "Settings.h"
#include "utils/FileSystemUtil.h"
#include "utils/Platform.h"
#include "utils/StringUtil.h"

#include <chrono>
#include <functional>

std::vector<MusicService*> MusicService::getAll()
{
	// The services drive batocera daemons
#ifdef BATOCERA
	static std::vector<MusicService*> services =
	{
		new RestMusicService("radio", "Internet Radio", 3679, LoginType::NONE),
		new RestMusicService("plex", "Plex", 3680),
		new RestMusicService("jellyfin", "Jellyfin", 3681),
		new RestMusicService("audius", "Audius", 3682, LoginType::NONE)
	};
#else
	static std::vector<MusicService*> services;
#endif
	return services;
}

std::vector<MusicService*> MusicService::getAvailable()
{
	std::vector<MusicService*> ret;
	for (auto service : getAll())
		if (service->isInstalled())
			ret.push_back(service);

	return ret;
}

MusicService* MusicService::get(const std::string& id)
{
	for (auto service : getAll())
		if (service->getId() == id)
			return service;

	return nullptr;
}

MusicService* MusicService::getSelected()
{
	std::string id = Settings::getInstance()->getString("audio.source");
	return id.empty() ? nullptr : get(id);
}

MusicService* MusicService::applySelection()
{
	auto selected = getSelected();
	for (auto service : getAvailable())
		if (service != selected)
			service->deactivate();

	if (selected != nullptr)
		selected->activate();

	return selected;
}

MusicService::MusicService() : mRunning(false), mReachable(false), mTrackChanged(false), mVolume(-1)
{
}

MusicService::~MusicService()
{
	stop();
}

std::string MusicService::findServiceScript() const
{
	for (auto dir : { "/userdata/system/services", "/usr/share/batocera/services" })
	{
		std::string script = std::string(dir) + "/" + getId();
		if (Utils::FileSystem::exists(script))
			return script;
	}

	return "";
}

int MusicService::runScript(const std::string& command)
{
	// Keep es_launch_stdout.log for the games
	Utils::Platform::ProcessStartInfo process(command);
#ifndef WIN32
	process.stdoutFilename = "musicservice.log";
	process.stderrFilename = "musicservice.log";
#endif
	return process.run();
}

bool MusicService::isInstalled() const
{
	return !findServiceScript().empty();
}

void MusicService::activate()
{
	runScript("batocera-services enable " + getId());
	runScript("batocera-services start " + getId());
	start();
}

bool MusicService::startService(int timeoutMs)
{
	runScript("batocera-services start " + getId());
	start();

	for (int waited = 0; ; waited += 250)
	{
		refresh();
		if (isReachable() || waited >= timeoutMs)
			break;

		std::this_thread::sleep_for(std::chrono::milliseconds(250));
	}

	return isReachable();
}

void MusicService::deactivate()
{
	stop();
	runScript("batocera-services stop " + getId());
	runScript("batocera-services disable " + getId());
}

void MusicService::start()
{
	if (mRunning)
		return;

	mRunning = true;
	mThread = std::thread(&MusicService::run, this);
}

void MusicService::stop()
{
	if (!mRunning)
		return;

	{
		std::unique_lock<std::mutex> lock(mMutex);
		mRunning = false;
	}
	mWake.notify_all();

	if (mThread.joinable())
		mThread.join();

	std::unique_lock<std::mutex> lock(mMutex);
	mReachable = false;
	mStatus = Status();
	mVolume = -1;
	mRetry.clear();
}

void MusicService::run()
{
	while (mRunning)
	{
		Command command;
		bool hasCommand = false;

		{
			std::unique_lock<std::mutex> lock(mMutex);
			if (!mCommands.empty())
			{
				command = mCommands.front();
				mCommands.pop_front();
				hasCommand = true;
			}
		}

		if (hasCommand)
		{
			// A daemon just started takes some seconds to log in : keep the playlist until it can play it
			bool linked;
			{
				std::unique_lock<std::mutex> lock(mMutex);
				linked = mStatus.linked;
			}

			if (command.action == Action::PLAY && (!linked || !runCommand(command)))
			{
				std::unique_lock<std::mutex> lock(mMutex);
				mRetry = { command };
			}
			else if (command.action != Action::PLAY)
				runCommand(command);

			continue;
		}

		updateStatus();

		{
			std::unique_lock<std::mutex> lock(mMutex);
			if (mStatus.linked && !mRetry.empty())
			{
				mCommands.push_front(mRetry.front());
				mRetry.clear();
				continue;
			}
		}

		// The daemon may not be started yet : poll it less often until it answers
		std::unique_lock<std::mutex> lock(mMutex);
		mWake.wait_for(lock, std::chrono::milliseconds(mReachable ? 1000 : 5000), [this] { return !mRunning || !mCommands.empty(); });
	}
}

void MusicService::refresh()
{
	updateStatus();
}

void MusicService::updateStatus()
{
	Status status;
	bool reachable = pollStatus(status);

	bool changed;
	{
		std::unique_lock<std::mutex> lock(mMutex);
		mReachable = reachable;
		changed = !status.trackId.empty() && status.trackId != mStatus.trackId;
		mStatus = status;
	}
	mStatusChanged.notify_all();

	if (!changed)
		return;

	std::string coverPath;
	if (!status.coverUrl.empty())
	{
		std::string dir = Utils::FileSystem::getTempPath() + "/musicservice";
		Utils::FileSystem::createDirectory(dir);

		// Radio station logos share names (favicon.ico) : name the file after the whole url, keep the image type
		std::string ext = Utils::String::toLower(Utils::FileSystem::getExtension(status.coverUrl.substr(0, status.coverUrl.find('?'))));
		if (ext != ".png" && ext != ".jpg" && ext != ".jpeg" && ext != ".gif" && ext != ".svg" && ext != ".ico")
			ext = ".jpg";

		coverPath = dir + "/" + getId() + "-" + std::to_string(std::hash<std::string>()(status.coverUrl)) + ext;
		if (!Utils::FileSystem::exists(coverPath))
		{
			// Covers are only needed for the current popup : keep the cache to a single file
			for (auto file : Utils::FileSystem::getDirContent(dir))
				Utils::FileSystem::removeFile(file);

			HttpReq req(status.coverUrl, coverPath);
			if (!req.wait())
				coverPath.clear();
		}
	}

	std::unique_lock<std::mutex> lock(mMutex);
	mCoverPath = coverPath;
	mTrackChanged = true;
}

bool MusicService::isReachable()
{
	std::unique_lock<std::mutex> lock(mMutex);
	return mReachable;
}

bool MusicService::isLinked()
{
	std::unique_lock<std::mutex> lock(mMutex);
	return mStatus.linked;
}

bool MusicService::isPlaying()
{
	std::unique_lock<std::mutex> lock(mMutex);
	return mStatus.playing;
}

bool MusicService::isUnplayable()
{
	std::unique_lock<std::mutex> lock(mMutex);
	return mStatus.unplayable;
}

std::string MusicService::getAccount()
{
	std::unique_lock<std::mutex> lock(mMutex);
	return mStatus.account;
}

MusicService::Status MusicService::getStatus()
{
	std::unique_lock<std::mutex> lock(mMutex);
	return mStatus;
}

bool MusicService::waitForTrackChange(const std::string& trackId, int timeoutMs)
{
	std::unique_lock<std::mutex> lock(mMutex);
	return mStatusChanged.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this, &trackId] { return !mRunning || mStatus.trackId != trackId; });
}

std::string MusicService::getCoverPath()
{
	std::unique_lock<std::mutex> lock(mMutex);
	return mCoverPath;
}

std::string MusicService::getTrackTitle()
{
	std::unique_lock<std::mutex> lock(mMutex);
	return mStatus.trackTitle;
}

bool MusicService::takeTrackChange(std::string& title, std::string& coverPath)
{
	std::unique_lock<std::mutex> lock(mMutex);
	if (!mTrackChanged)
		return false;

	mTrackChanged = false;
	title = mStatus.trackTitle;
	coverPath = mCoverPath;
	return true;
}

void MusicService::queueCommand(const Command& command)
{
	{
		std::unique_lock<std::mutex> lock(mMutex);
		mCommands.push_back(command);
	}
	mWake.notify_all();
}

void MusicService::play(const std::string& playlistId)
{
	if (playlistId.empty())
		return;

	Command command;
	command.action = Action::PLAY;
	command.id = playlistId;
	queueCommand(command);
}

void MusicService::pause()
{
	queueCommand({ Action::PAUSE });
}

void MusicService::resume()
{
	queueCommand({ Action::RESUME });
}

void MusicService::next()
{
	queueCommand({ Action::NEXT });
}

void MusicService::previous()
{
	queueCommand({ Action::PREVIOUS });
}

void MusicService::skipTo(int index)
{
	Command command;
	command.action = Action::SKIP_TO;
	command.value = index;
	queueCommand(command);
}

void MusicService::setVolume(int percent)
{
	{
		std::unique_lock<std::mutex> lock(mMutex);
		if (percent == mVolume)
			return;

		mVolume = percent;
	}

	Command command;
	command.action = Action::VOLUME;
	command.value = percent;
	queueCommand(command);
}
