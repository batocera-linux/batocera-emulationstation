#include "FavoriteMusicManager.h"
#include "AudioManager.h"

#include "Log.h"
#include "Settings.h"
#include "PowerSaver.h"
#include "Sound.h"
#include <SDL.h>
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"
#include "utils/Randomizer.h"
#include "SystemConf.h"
#include "ThemeData.h"
#include "Paths.h"
#include "streaming/MusicService.h"
#include "LocaleES.h"
#include "id3v2lib/include/id3v2lib.h"

#include <fstream>
#include <sstream>
#include <vector>
#include <string>
#include <algorithm>

#ifdef WIN32
#include <time.h>
#else
#include <unistd.h>
#endif

// batocera
// Size of last played music history as a percentage of file total
#define LAST_PLAYED_SIZE 0.4

AudioManager* AudioManager::sInstance = NULL;
std::vector<std::shared_ptr<Sound>> AudioManager::sSoundVector;

AudioManager::AudioManager() : mInitialized(false), mCurrentMusic(nullptr), mMusicVolume(MIX_MAX_VOLUME), mVideoPlaying(false), mStreaming(false), mKeepStreaming(false), mStreamWaitStart(0), mStreamFallback(false), mStreamService(nullptr)
{
	init();
}

AudioManager::~AudioManager()
{
	deinit();
}

AudioManager* AudioManager::getInstance()
{
	//check if an AudioManager instance is already created, if not create one
	if (sInstance == nullptr)
		sInstance = new AudioManager();

	return sInstance;
}

bool AudioManager::isInitialized()
{
	if (sInstance == nullptr)
		return false;

	return sInstance->mInitialized;
}

void AudioManager::init()
{
	if (mInitialized)
		return;
	
	mSongNameChanged = false;
	mKeepStreaming = false;
	mPlayingSystemThemeSong = "none";
	std::deque<std::string> mLastPlayed;

#ifdef __linux__
	SDL_SetHint(SDL_HINT_AUDIODRIVER, "pipewire,alsa");
#endif

	if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
	{
		LOG(LogError) << "Error initializing SDL audio!\n" << SDL_GetError();
		return;
	}

	int audioRate = 44100;
	int audioChunk = 4096;
#if defined(__linux__) && !defined(BCM2711)
	audioRate = 48000;
#endif
	// Match the PipeWire graph so a video preview's stream doesn't change the quantum under the music
	const char* audioDriver = SDL_GetCurrentAudioDriver();
	if (audioDriver != nullptr && std::string(audioDriver) == "pipewire")
		audioChunk = 1024;

	// Open the audio device and pause
	if (Mix_OpenAudio(audioRate, MIX_DEFAULT_FORMAT, 2, audioChunk) < 0)
	{
		mMusicVolume = 0;
		LOG(LogError) << "MUSIC Error - Unable to open SDLMixer audio: " << SDL_GetError() << std::endl;
	}
	else
	{
		LOG(LogInfo) << "SDL AUDIO Initialized";
		mInitialized = true;

		// Reload known sounds
		for (unsigned int i = 0; i < sSoundVector.size(); i++)
			sSoundVector[i]->init();

		mMusicVolume = getMaxMusicVolume();
		Mix_VolumeMusic(mMusicVolume);
	}
}


void AudioManager::deinit()
{
	if (!mInitialized)
		return;

	LOG(LogDebug) << "AudioManager::deinit";

	mInitialized = false;

	//stop all playback
	stop();
	stopMusic();

	// Free known sounds from memory
	for (unsigned int i = 0; i < sSoundVector.size(); i++)
		sSoundVector[i]->deinit();

	Mix_HookMusicFinished(nullptr);
	Mix_HaltMusic();

	//completely tear down SDL audio. else SDL hogs audio resources and emulators might fail to start...
	Mix_CloseAudio();
	SDL_QuitSubSystem(SDL_INIT_AUDIO);

	LOG(LogInfo) << "SDL AUDIO Deinitialized";
}

void AudioManager::registerSound(std::shared_ptr<Sound> & sound)
{
	getInstance();
	sSoundVector.push_back(sound);
}

void AudioManager::unregisterSound(std::shared_ptr<Sound> & sound)
{
	getInstance();
	for (unsigned int i = 0; i < sSoundVector.size(); i++)
	{
		if (sSoundVector.at(i) == sound)
		{
			sSoundVector[i]->stop();
			sSoundVector.erase(sSoundVector.cbegin() + i);
			return;
		}
	}
	LOG(LogWarning) << "AudioManager Error - tried to unregister a sound that wasn't registered!";
}

void AudioManager::play()
{
	getInstance();
}

void AudioManager::stop()
{
	// Stop playing all Sounds
	for (unsigned int i = 0; i < sSoundVector.size(); i++)
		if (sSoundVector.at(i)->isPlaying())
			sSoundVector[i]->stop();
}

void AudioManager::getMusicIn(const std::string &path, std::vector<std::string>& all_matching_files)
{
	if (!Utils::FileSystem::isDirectory(path))
		return;

	bool anySystem = !Settings::getInstance()->getBool("audio.persystem");

	auto dirContent = Utils::FileSystem::getDirContent(path);
	for (auto it = dirContent.cbegin(); it != dirContent.cend(); ++it)
	{
		if (Utils::FileSystem::isDirectory(*it))
		{
			if (*it == "." || *it == "..")
				continue;

			if (anySystem || mSystemName == Utils::FileSystem::getFileName(*it))
				getMusicIn(*it, all_matching_files);
		}
		else if (Utils::FileSystem::isAudio(*it))
			all_matching_files.push_back(*it);
	}
}

// batocera
// Add the current song to the last played history, truncating as needed
void AudioManager::addLastPlayed(const std::string& newSong, int totalMusic)
{
	int historySize = std::floor(totalMusic * LAST_PLAYED_SIZE);
	if (historySize < 1)
	{
		// Number of songs is too small to bother with
		return;
	}
	
	while (mLastPlayed.size() > historySize)
		mLastPlayed.pop_back();

	mLastPlayed.push_front(newSong);
	
	LOG(LogDebug) << "Adding " << newSong << " to last played, " << mLastPlayed.size() << " in history";
}

// batocera
// Check if current song exists in last played history
bool AudioManager::songWasPlayedRecently(const std::string& song)
{
	for (std::string i : mLastPlayed)
	{
		if (song == i)
		{
			return true;
		}
	}
	return false;
}

void AudioManager::playRandomMusic(bool continueIfPlaying)
{
    if (!Settings::BackgroundMusic())
        return;

    if (playStreamMusic(continueIfPlaying) || waitingForStream())
        return;

    if (Settings::getInstance()->getBool("audio.useFavoriteMusic"))
    {
        std::string favoritesFile = FavoriteMusicManager::getFavoriteMusicFilePath();
        auto favorites = FavoriteMusicManager::loadFavoriteSongs(favoritesFile);

        if (favorites.empty())
        {
            LOG(LogInfo) << "No favorite music found in " << favoritesFile;
            Settings::getInstance()->setBool("audio.useFavoriteMusic", false);
            Settings::getInstance()->saveFile();
        }
        else
        {
            // Normal favorite playback logic
            int randomIndex = Randomizer::random(favorites.size());
            std::string chosenSongPath = favorites[randomIndex].first;

            if (mCurrentMusic != nullptr && continueIfPlaying)
                return;

            LOG(LogInfo) << "Playing favorite music: " << favorites[randomIndex].second
                        << " (" << chosenSongPath << ")";
            playMusic(chosenSongPath);
            playSong(chosenSongPath);
            addLastPlayed(chosenSongPath, favorites.size());
            mPlayingSystemThemeSong = "";
            return;
        }
    }

	if (mCurrentMusic != nullptr && continueIfPlaying)
		return;

    std::vector<std::string> musics;

    if (!mCurrentThemeMusicDirectory.empty())
        getMusicIn(mCurrentThemeMusicDirectory, musics);

    if (musics.empty())
        getMusicIn(Paths::getUserMusicPath(), musics);

    if (musics.empty())
        getMusicIn(Paths::getMusicPath(), musics);

    if (musics.empty())
        getMusicIn(Paths::getUserEmulationStationPath() + "/music", musics);

    if (musics.empty())
        return;
retry:

    int randomIndex = Randomizer::random(musics.size());

	int maxRecent = musics.size() - 1; // Security for retry goto
    while (maxRecent > 0 && songWasPlayedRecently(musics[randomIndex]))
    {
        LOG(LogDebug) << "Music "" << musics.at(randomIndex) << "" was played recently, trying again";
        randomIndex = Randomizer::random(musics.size());

		maxRecent--;
    }

	std::string path = musics[randomIndex];
    playMusic(path);

	if (mInitialized && mCurrentMusic == nullptr && Settings::BackgroundMusic() && musics.size() > 1)
	{
		musics.erase(std::remove(musics.begin(), musics.end(), path), musics.end());		
		goto retry;
	}

    playSong(path);
    addLastPlayed(path, musics.size());
    mPlayingSystemThemeSong = "";
}

static std::string utf16_to_utf8(const std::u16string& u16)
{
    std::string out;
    out.reserve(u16.size() * 3); // upper bound for BMP chars

    for (size_t i = 0; i < u16.size(); ++i)
    {
        uint32_t code = u16[i];

        // Handle surrogate pairs (just in case)
        if (code >= 0xD800 && code <= 0xDBFF && (i + 1) < u16.size())
        {
            uint32_t low = u16[i + 1];
            if (low >= 0xDC00 && low <= 0xDFFF)
            {
                code = (((code - 0xD800) << 10) | (low - 0xDC00)) + 0x10000;
                ++i; // consumed low surrogate
            }
        }

        if (code <= 0x7F)
        {
            out.push_back(static_cast<char>(code));
        }
        else if (code <= 0x7FF)
        {
            out.push_back(static_cast<char>(0xC0 | (code >> 6)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
        else if (code <= 0xFFFF)
        {
            out.push_back(static_cast<char>(0xE0 | (code >> 12)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
        else
        {
            out.push_back(static_cast<char>(0xF0 | (code >> 18)));
            out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
    }

    return out;
}

static std::string decode_text_frame(const ID3v2_TextFrameData* data)
{
    if (!data || !data->text || data->size <= 0)
        return {};

    const unsigned char* bytes =
        reinterpret_cast<const unsigned char*>(data->text);
    size_t len = static_cast<size_t>(data->size);

    // ISO-8859-1 / “ANSI” branch
    if (data->encoding == ID3v2_ENCODING_ISO)
    {
        if (len > 0 && bytes[len - 1] == 0x00)
            --len; // drop trailing NUL

        return std::string(reinterpret_cast<const char*>(bytes),
                           reinterpret_cast<const char*>(bytes) + len);
    }

    // UNICODE branch: UTF‑16 with BOM + 0x0000 terminator
    if (len < 4)
        return {};

    bool little_endian = false;
    size_t offset = 0;

    if (bytes[0] == 0xFF && bytes[1] == 0xFE) {
        little_endian = true;
        offset = 2;
    } else if (bytes[0] == 0xFE && bytes[1] == 0xFF) {
        little_endian = false;
        offset = 2;
    }

    if (offset >= len)
        return {};

    const unsigned char* p = bytes + offset;
    len -= offset;

    // Trim trailing UTF‑16 0x0000
    if (len >= 2 && p[len - 2] == 0x00 && p[len - 1] == 0x00)
        len -= 2;

    std::u16string u16;
    u16.reserve(len / 2);

    for (size_t i = 0; i + 1 < len; i += 2)
    {
        char16_t ch;
        if (little_endian)
            ch = static_cast<char16_t>(p[i] | (p[i + 1] << 8));
        else
            ch = static_cast<char16_t>(p[i + 1] | (p[i] << 8));

        u16.push_back(ch);
    }

	return utf16_to_utf8(u16);
}

void AudioManager::playMusic(const std::string& path)
{
	if (!mInitialized)
		return;

	// free the previous music
	stopMusic(false);

	if (!Settings::BackgroundMusic())
		return;

	// load a new music
	std::unique_lock<std::recursive_mutex> lock(mSongLock);
	mCurrentMusic = Mix_LoadMUS(path.c_str());
	if (mCurrentMusic == NULL)
	{
		LOG(LogError) << Mix_GetError() << " for " << path;
		return;
	}

	if (Mix_FadeInMusic(mCurrentMusic, 1, 1000) == -1)
	{
		stopMusic();
		return;
	}

	mCurrentMusicPath = path;
	Mix_HookMusicFinished(AudioManager::musicEnd_callback);
}

void AudioManager::musicEnd_callback()
{
	if (!AudioManager::getInstance()->mPlayingSystemThemeSong.empty())
	{
		AudioManager::getInstance()->playMusic(AudioManager::getInstance()->mPlayingSystemThemeSong);
		return;
	}

	AudioManager::getInstance()->playRandomMusic(false);
}

void AudioManager::stopMusic(bool fadeOut)
{
	if (mStreaming)
	{
		mStreaming = false;
		if (mStreamService != nullptr && !mKeepStreaming)
			mStreamService->pause();
	}

	if (mCurrentMusic == NULL)
		return;

	Mix_HookMusicFinished(nullptr);

	if (fadeOut)
	{
		// Fade-out is nicer !
		while (!Mix_FadeOutMusic(500) && Mix_PlayingMusic())
			SDL_Delay(100);
	}

	std::unique_lock<std::recursive_mutex> lock(mSongLock);
	Mix_HaltMusic();
	Mix_FreeMusic(mCurrentMusic);
	mCurrentMusicPath = "";
	mCurrentMusic = NULL;
}

std::string AudioManager::getCurrentSongPath() const
{
    return mCurrentMusicPath;  
}

// Fast string hash in order to use strings in switch/case
// How does this work? Look for Dan Bernstein hash on the internet
constexpr unsigned int sthash(const char *s, int off = 0)
{
	return !s[off] ? 5381 : (sthash(s, off+1)*33) ^ s[off];
}

void AudioManager::setSongName(const std::string& song, const std::string& title, const std::string& artist)
{
	if (song == mCurrentSong)
		return;

	std::unique_lock<std::recursive_mutex> lock(mSongLock);
	mCurrentSong = song;
	mCurrentSongTitle = title.empty() ? song : title;
	mCurrentSongArtist = artist;
	mCurrentSongImage = "";
	mSongNameChanged = true;
}

// Files without tags are named "Artist - Title"
void AudioManager::setSongNameFromFile(const std::string& path)
{
	std::string stem = Utils::FileSystem::getStem(path);
	auto dash = stem.find(" - ");
	if (dash == std::string::npos)
		setSongName(stem);
	else
		setSongName(stem, Utils::String::trim(stem.substr(dash + 3)), Utils::String::trim(stem.substr(0, dash)));
}

void AudioManager::setSongImage(const std::string& image)
{
	std::unique_lock<std::recursive_mutex> lock(mSongLock);
	mCurrentSongImage = image;
}

void AudioManager::playSong(const std::string& song)
{
	if (song == mCurrentSong)
		return;

	if (song.empty())
	{
		std::unique_lock<std::recursive_mutex> lock(mSongLock);
		mSongNameChanged = true;
		mCurrentSong = "";
		mCurrentSongTitle = "";
		mCurrentSongArtist = "";
		mCurrentSongImage = "";
		return;
	}

	std::string ext = Utils::String::toLower(Utils::FileSystem::getExtension(song));
	// chiptunes mod song titles parsing
	if (ext == ".mod" || ext == ".s3m" || ext == ".stm" || ext == ".669" || ext == ".mtm" || ext == ".far" || ext == ".xm" || ext == ".it" )
	{
		int title_offset;
		int title_break;
		struct {
			char title[108] = "";
		} info;
		switch (sthash(ext.c_str())) {
			case sthash(".mod"):
			case sthash(".stm"):
				title_offset = 0;
				title_break = 20;
				break;
			case sthash(".s3m"):
				title_offset = 0;
				title_break = 28;
				break;
			case sthash(".669"):
				title_offset = 0;
				title_break = 108;
				break;
			case sthash(".mtm"):
			case sthash(".it"):
				title_offset = 4;
				title_break = 20;
				break;
			case sthash(".far"):
				title_offset = 4;
				title_break = 40;
				break;
			case sthash(".xm"):
				title_offset = 17;
				title_break = 20;
				break;
			default:
				LOG(LogError) << "Error AudioManager unexpected case while loading mofile " << song;
				setSongNameFromFile(song);
				return;
		}

		FILE* file = fopen(song.c_str(), "r");
		if (file != NULL)
		{
			if (fseek(file, title_offset, SEEK_SET) < 0)
				LOG(LogError) << "Error AudioManager seeking " << song;
			else if (fread(&info, sizeof(info), 1, file) != 1)
				LOG(LogError) << "Error AudioManager reading " << song;
			else  
			{
				info.title[title_break] = '\0';

				std::string name = info.title;
				if (!name.empty())
				{
					setSongName(name);
					fclose(file);
					return;
				}
			}

			fclose(file);
		}
		else
			LOG(LogError) << "Error AudioManager opening modfile " << song;
	}

	// now only mp3 will be parsed for ID3: .ogg, .wav and .flac will display file name
	if (ext != ".mp3")
	{
		setSongNameFromFile(song);
		return;
	}

	LOG(LogDebug) << "AudioManager::setSongName";

	// First let's try with an ID3 v2 tag
	ID3v2_Tag* tag = ID3v2_read_tag(song.c_str());
	if (tag != nullptr)
	{
		ID3v2_TextFrame* title_frame = ID3v2_Tag_get_title_frame(tag);
		if (title_frame != nullptr)
		{
			std::string title = Utils::String::trim(decode_text_frame(title_frame->data));
			std::string artist;

			ID3v2_TextFrame* artist_frame = ID3v2_Tag_get_artist_frame(tag);
			if (artist_frame != nullptr)
			{
				artist = Utils::String::trim(decode_text_frame(artist_frame->data));
				free(artist_frame);
			}

			setSongName(artist.empty() ? title : title + " - " + artist, title, artist);

#ifdef BATOCERA
			// The album cover goes in the popup and the control center
			ID3v2_ApicFrame* cover = ID3v2_Tag_get_album_cover_frame(tag);
			if (cover != nullptr && cover->data != nullptr && cover->data->data != nullptr && cover->data->picture_size > 0)
			{
				std::string dir = Utils::FileSystem::getTempPath() + "/musicservice";
				Utils::FileSystem::createDirectory(dir);

				std::string mime = cover->data->mime_type != nullptr ? cover->data->mime_type : "";
				std::string path = dir + "/local-" + std::to_string(std::hash<std::string>()(song)) + (mime == ID3v2_MIME_TYPE_PNG ? ".png" : ".jpg");
				if (!Utils::FileSystem::exists(path))
				{
					for (auto file : Utils::FileSystem::getDirContent(dir))
						if (Utils::String::startsWith(Utils::FileSystem::getFileName(file), "local-"))
							Utils::FileSystem::removeFile(file);

					std::ofstream out(path, std::ios::binary);
					out.write(cover->data->data, cover->data->picture_size);
				}

				setSongImage(path);
			}
#endif

			free(title_frame);
			free(tag);
			return;
		}
		free(tag);
	}

	// Then, if no v2, let's try with an ID3 v1 tag	
	struct {
		char tag[3];	// i.e. "TAG"
		char title[30];
		char artist[30];
		char album[30];
		char year[4];
		char comment[30];
		unsigned char genre;
	} info;

	FILE* file = fopen(song.c_str(), "r");
	if (file != NULL)
	{
		if (fseek(file, -128, SEEK_END) < 0)
			LOG(LogError) << "Error AudioManager seeking " << song;
		else if (fread(&info, sizeof(info), 1, file) != 1)
			LOG(LogError) << "Error AudioManager reading " << song;
		else if (strncmp(info.tag, "TAG", 3) == 0) 
		{
			std::string songTitle = Utils::String::trim(std::string(info.title, strnlen(info.title, 30)));
			std::string songArtist = Utils::String::trim(std::string(info.artist, strnlen(info.artist, 30)));
			setSongName(songArtist.empty() ? songTitle : songTitle + " - " + songArtist, songTitle, songArtist);
			fclose(file);
			return;
		}

		fclose(file);
	}
	else
		LOG(LogError) << "Error AudioManager opening mp3 file " << song;

	setSongNameFromFile(song);
}

void AudioManager::changePlaylist(const std::shared_ptr<ThemeData>& theme, bool force)
{
	// A new system can start the music again.
	if (PowerSaver::isScreenSaverActive() && Settings::getInstance()->getBool("StopMusicOnScreenSaver") &&
		Settings::getInstance()->getString("ScreenSaverBehavior") == "attract mode")
		return;

	if (theme == nullptr)
		return;

	if (!force && mSystemName == theme->getSystemThemeFolder())
		return;

	mSystemName = theme->getSystemThemeFolder();
	mCurrentThemeMusicDirectory = "";

	if (!Settings::BackgroundMusic())
		return;

	// A stream plays the same for every system : carry on with it (a game paused it, or it kept playing)
	if (mStreaming || playStreamMusic(true))
		return;

	const ThemeData::ThemeElement* elem = theme->getElement("system", "directory", "sound");

	if (Settings::getInstance()->getBool("audio.thememusics"))
	{
		if (elem && elem->has("path") && !Settings::getInstance()->getBool("audio.persystem"))
			mCurrentThemeMusicDirectory = elem->get<std::string>("path");

		std::string bgSound;

		elem = theme->getElement("system", "bgsound", "sound");
		if (elem && elem->has("path") && Utils::FileSystem::exists(elem->get<std::string>("path")))
		{
			bgSound = Utils::FileSystem::getCanonicalPath(elem->get<std::string>("path"));
			if (bgSound == mCurrentMusicPath)
				return;
		}

		// Found a music for the system
		if (!bgSound.empty())
		{
			mPlayingSystemThemeSong = bgSound;
			playMusic(bgSound);			
			return;
		}
	}
	
	if (force || !mPlayingSystemThemeSong.empty() || Settings::getInstance()->getBool("audio.persystem"))
		playRandomMusic(false);
}

static bool shouldDuckMusic(bool videoPlaying)
{
	return videoPlaying && AudioManager::getVideoVolume() > 0;
}

void AudioManager::setVideoPlaying(bool state)
{
	if (sInstance == nullptr || !sInstance->mInitialized || !Settings::BackgroundMusic())
		return;
	
	if (state && (!Settings::getInstance()->getBool("VideoLowersMusic") || !Settings::getInstance()->getBool("VideoAudio")))
	{
		sInstance->mVideoPlaying = false;
		return;
	}

	sInstance->mVideoPlaying = state;
}

// Use a logarithmic volume curve for more natural perceived loudness.
// Map 1–100% to equal dB steps, reserving 0% for mute.
// Round only when converting to the output device's volume scale.
static double volumeGain(int percent)
{
	if (percent <= 0)
		return 0.0;
	if (percent >= 100)
		return 1.0;

	return std::pow(double(MIX_MAX_VOLUME), (percent - 100) / 99.0);
}

int AudioManager::streamVolume(int linearVolume)
{
	return static_cast<int>(std::lround(volumeGain(linearVolume) * 100));
}

static int toMixerVolume(int percent)
{
	return static_cast<int>(std::lround(volumeGain(percent) * MIX_MAX_VOLUME));
}

void AudioManager::updateVideoVolume()
{
	static int lastPercent = 100;
	const int percent = Settings::getInstance()->getInt("VideoVolume");
	if (percent == lastPercent)
		return;

	lastPercent = percent;
	// Convert on the UI thread so SDL's audio callback only reads the mixer level.
	sVideoVolume = toMixerVolume(percent);
}

int AudioManager::getMaxMusicVolume()
{
	return toMixerVolume(Settings::getInstance()->getInt("MusicVolume"));
}

// Hands the music over to the selected streaming service, false when it can't play (not linked, daemon down)
bool AudioManager::playStreamMusic(bool continueIfPlaying)
{
	auto service = MusicService::getSelected();
	if (service == nullptr)
		return false;

	service->start();

	if (!service->isLinked() || service->isUnplayable())
		return false;

	if (!mStreaming)
	{
		stopMusic(false);
		mPlayingSystemThemeSong = "";
		mStreaming = true;
		mStreamService = service;
		mStreamWaitStart = 0;
		mStreamFallback = false;
	}

	if (service->isPlaying())
	{
		if (!continueIfPlaying)
			service->next();
	}
	else if (service->getTrackTitle().empty())
		service->play(Settings::getInstance()->getString("audio." + service->getId() + ".playlist"));
	else
		service->resume();

	return true;
}

void AudioManager::prepareGameLaunch()
{
	// a plain percentage : the curve of the music volume loses the stream under the game
	mKeepStreaming = mStreaming && mStreamService != nullptr && Settings::getInstance()->getBool("audio.stream_in_games");
	if (mKeepStreaming)
		mStreamService->setVolume(std::min(100, Settings::getInstance()->getInt("audio.ingame_volume")));
}

// The daemon needs some seconds after a boot or a source change : the local music only
// plays if the service still hasn't answered after STREAM_WAIT_MS
static const unsigned int STREAM_WAIT_MS = 30000;

bool AudioManager::waitingForStream()
{
	auto service = MusicService::getSelected();
	if (service == nullptr || mStreamFallback || service->isUnplayable())
		return false;

	unsigned int now = SDL_GetTicks();
	if (mStreamWaitStart == 0)
		mStreamWaitStart = now;

	if (now - mStreamWaitStart < STREAM_WAIT_MS)
		return true;

	mStreamFallback = true;
	return false;
}

// The stream ES hands the music to, also while a game runs when it keeps playing
MusicService* AudioManager::activeStream()
{
	return mStreaming || mKeepStreaming ? mStreamService : nullptr;
}

void AudioManager::changeSource()
{
	auto previous = mStreamService;
	auto selected = MusicService::applySelection();

	stopMusic(false);
	if (previous != nullptr && previous != selected)
		previous->stop();

	mStreamService = nullptr;
	mStreamWaitStart = 0;
	mStreamFallback = false;
	playRandomMusic(false);
}

void AudioManager::togglePause()
{
	if (auto stream = activeStream())
	{
		if (stream->isPlaying())
			stream->pause();
		else
			stream->resume();
		return;
	}

	if (!mInitialized)
		return;

	if (mCurrentMusic == nullptr)
	{
		playRandomMusic();
		return;
	}

	if (Mix_PausedMusic())
		Mix_ResumeMusic();
	else
		Mix_PauseMusic();
}

void AudioManager::nextSong()
{
	if (auto stream = activeStream())
		stream->next();
	else if (mInitialized)
		playRandomMusic(false);
}

void AudioManager::previousSong()
{
	if (auto stream = activeStream())
	{
		stream->previous();
		return;
	}

	if (!mInitialized)
		return;

	// mLastPlayed starts with the current song
	if (mLastPlayed.size() < 2)
		return;

	std::string path = mLastPlayed[1];
	mLastPlayed.pop_front();
	playMusic(path);
	playSong(path);
	mPlayingSystemThemeSong = "";
}

AudioManager::MusicInfo AudioManager::getMusicInfo()
{
	MusicInfo info;

	// the local music fills in while the selected service is offline or has nothing to play
	auto service = MusicService::getSelected();
	if (service != nullptr && service->isLinked() && (activeStream() != nullptr || mCurrentMusic == nullptr))
	{
		auto status = service->getStatus();
		info.source = service->getId();
		info.sourceName = service->getName();
		info.context = status.context;
		info.title = status.trackName;
		info.artist = status.trackArtist;
		info.album = status.trackAlbum;
		info.cover = status.coverUrl;
		info.playing = status.playing;
		info.paused = status.paused;
		info.live = status.live;
		info.position = status.positionMs / 1000;
		info.duration = status.durationMs / 1000;
		return info;
	}

	info.sourceName = _("Local files");

	std::unique_lock<std::recursive_mutex> lock(mSongLock);
	if (!mInitialized || mCurrentMusic == nullptr)
		return info;

	info.title = mCurrentSongTitle;
	info.artist = mCurrentSongArtist;
	info.cover = mCurrentSongImage;
	info.paused = Mix_PausedMusic() != 0;
	info.playing = !info.paused;
#if SDL_MIXER_MAJOR_VERSION > 2 || (SDL_MIXER_MAJOR_VERSION == 2 && SDL_MIXER_MINOR_VERSION >= 6)
	info.position = (int)Mix_GetMusicPosition(mCurrentMusic);
	info.duration = std::max(0, (int)Mix_MusicDuration(mCurrentMusic));
#endif
	return info;
}

std::string AudioManager::takeStreamError()
{
	std::string error = mStreamError;
	mStreamError.clear();
	return error;
}

void AudioManager::updateStreamMusic()
{
	auto service = MusicService::getSelected();

	// The source changed in the menu
	if (mStreamService != nullptr && mStreamService != service)
	{
		auto previous = mStreamService;
		stopMusic(false);
		previous->stop();
		mStreamService = nullptr;
		mStreamWaitStart = 0;
		mStreamFallback = false;
		playRandomMusic(false);
		return;
	}

	if (service == nullptr)
		return;

	service->start();

	if (!mStreaming)
	{
		// The daemon answers some seconds after ES starts, or plays again once another playlist is picked :
		// take over from the local music then. Nothing plays while waiting for it, the local music once that ends.
		if (service->isLinked() && !service->isUnplayable())
			playRandomMusic();
		else if (mCurrentMusic == nullptr && mStreamWaitStart != 0 && !mStreamFallback && !waitingForStream())
			playRandomMusic();

		return;
	}

	if (!service->isLinked() || service->isUnplayable())
	{
		if (service->isUnplayable() && service->getStatus().offline)
			mStreamError = Utils::String::format(_("%s IS OFFLINE").c_str(), service->getName().c_str());
		else if (service->isUnplayable())
			mStreamError = Utils::String::format(_("%s : NOTHING TO PLAY IN THIS PLAYLIST").c_str(), service->getName().c_str());
		else
			mStreamError = Utils::String::format(_("%s IS NOT ANSWERING").c_str(), service->getName().c_str());

		mStreaming = false;
		playRandomMusic();
		return;
	}

	int volume = streamVolume(Settings::getInstance()->getInt("MusicVolume"));
	if (shouldDuckMusic(mVideoPlaying) && volume > 0)
		volume = std::max(1, volume / 5);
	service->setVolume(volume);

	std::string title, cover;
	if (service->takeTrackChange(title, cover) && title != mCurrentSong)
	{
		std::unique_lock<std::recursive_mutex> lock(mSongLock);
		mCurrentSong = title;
		mCurrentSongImage = cover;
		mSongNameChanged = true;
	}
}

void AudioManager::update(int deltaTime)
{
	updateVideoVolume();

	if (sInstance == nullptr || !sInstance->mInitialized || !Settings::BackgroundMusic())
		return;

	sInstance->updateStreamMusic();
	if (sInstance->mStreaming)
		return;

	float deltaVol = deltaTime / 8.0f;

//	#define MINVOL 5

	int maxVol = getMaxMusicVolume();
	int minVol = maxVol / 20;
	if (maxVol > 0 && minVol == 0)
		minVol = 1;

	const bool duckMusic = shouldDuckMusic(sInstance->mVideoPlaying);
	if (duckMusic && sInstance->mMusicVolume != minVol)
	{		
		if (sInstance->mMusicVolume > minVol)
		{
			sInstance->mMusicVolume -= deltaVol;
			if (sInstance->mMusicVolume < minVol)
				sInstance->mMusicVolume = minVol;
		}

		Mix_VolumeMusic((int)sInstance->mMusicVolume);
	}
	else if (!duckMusic && sInstance->mMusicVolume != maxVol)
	{
		if (sInstance->mMusicVolume < maxVol)
		{
			sInstance->mMusicVolume += deltaVol;
			if (sInstance->mMusicVolume > maxVol)
				sInstance->mMusicVolume = maxVol;
		}
		else
			sInstance->mMusicVolume = maxVol;

		Mix_VolumeMusic((int)sInstance->mMusicVolume);
	}
}
