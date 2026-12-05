#pragma once
#ifndef ES_CORE_STREAMING_MUSIC_SERVICE_H
#define ES_CORE_STREAMING_MUSIC_SERVICE_H

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct MusicPlaylist
{
	std::string id;
	std::string name;
	std::string owner;
	int length = 0;
};

struct MusicTrack
{
	std::string name;
	std::string artist;
	std::string coverUrl;
};

// A streaming music backend : ES only drives it, the audio is played by its own daemon.
// A worker thread polls the backend and runs the playback commands, so the main thread
// never waits on it except in the calls meant for menus (refresh, getPairingCode, getPlaylists).
class MusicService
{
public:
	enum class LoginType
	{
		NONE,		// nothing to do, e.g. internet radio
		CODE,		// a link and a code to approve from a phone
		CREDENTIALS	// server, user and password typed in ES
	};

	struct Status
	{
		bool linked = false;
		bool playing = false;
		bool paused = false;
		bool unplayable = false;	// the playlist has nothing the service can play
		bool offline = false;		// ... because its server or the internet doesn't answer
		bool live = false;			// a radio stream : no position, no end
		std::string account;
		std::string trackId;
		std::string trackTitle;		// "name - artists", for the popups
		std::string trackName;
		std::string trackArtist;
		std::string trackAlbum;
		std::string context;		// the playlist being played
		std::string coverUrl;
		int positionMs = 0;
		int durationMs = 0;
	};

	static std::vector<MusicService*> getAll();
	static std::vector<MusicService*> getAvailable();
	static MusicService* get(const std::string& id);

	// The service picked as the music source, nullptr for local files
	static MusicService* getSelected();

	// Starts the service audio.source names and stops the others
	static MusicService* applySelection();

	virtual ~MusicService();

	virtual std::string getId() const = 0;		// the audio.source value, and the batocera service it runs
	virtual std::string getName() const = 0;
	virtual LoginType getLoginType() const = 0;
	virtual bool isInstalled() const;

	// Enables and starts its batocera service, or stops it
	void activate();
	void deactivate();

	// Starts its batocera service for this session only and waits for it to answer
	bool startService(int timeoutMs = 5000);

	void start();
	void stop();
	void refresh();

	bool isReachable();
	bool isLinked();
	bool isPlaying();
	bool isUnplayable();
	std::string getAccount();
	std::string getTrackTitle();
	Status getStatus();
	std::string getCoverPath();

	// Waits for the worker to see another track than this one, e.g. after next()
	bool waitForTrackChange(const std::string& trackId, int timeoutMs = 1500);

	// True once per track change, with "title - artists" and a local cover file (may be empty)
	bool takeTrackChange(std::string& title, std::string& coverPath);

	void play(const std::string& playlistId);
	void pause();
	void resume();
	void next();
	void previous();
	void skipTo(int index);		// an entry of getQueue()
	void setVolume(int percent);

	struct Pairing
	{
		std::string url;			// to open on a phone, shown as a QR code
		std::string code;			// to enter there when the link doesn't carry it
		std::string error;			// why the backend can't pair
		std::vector<std::string> fields;	// what to ask the user for to get past the error
	};

	virtual bool getPairing(Pairing& pairing) { return false; }
	virtual bool setPairingFields(const std::vector<std::pair<std::string, std::string>>& values) { return false; }
	virtual std::vector<MusicPlaylist> getPlaylists() = 0;
	virtual std::vector<MusicTrack> getQueue(int count) { return std::vector<MusicTrack>(); }
	virtual void logout() = 0;

protected:
	enum class Action { PLAY, PAUSE, RESUME, NEXT, PREVIOUS, SKIP_TO, VOLUME };

	struct Command
	{
		Action action;
		std::string id;
		int value = 0;
	};

	MusicService();

	// Worker thread side : false when the backend doesn't answer
	virtual bool pollStatus(Status& status) = 0;
	virtual bool runCommand(const Command& command) = 0;

	std::string findServiceScript() const;
	static int runScript(const std::string& command);

private:
	void run();
	void updateStatus();
	void queueCommand(const Command& command);

	std::thread mThread;
	std::atomic<bool> mRunning;
	std::mutex mMutex;
	std::condition_variable mWake;
	std::condition_variable mStatusChanged;
	std::deque<Command> mCommands;
	std::vector<Command> mRetry;	// a play sent before the daemon answered, sent again once it does

	bool mReachable;
	Status mStatus;
	std::string mCoverPath;
	bool mTrackChanged;
	int mVolume;
};

#endif
