#include "SystemScreenSaver.h"

#ifdef _RPI_
#include "components/VideoPlayerComponent.h"
#endif
#include "components/VideoFFmpegComponent.h"
#include "utils/FileSystemUtil.h"
#include "views/gamelist/IGameListView.h"
#include "views/ViewController.h"
#include "views/SystemView.h"
#include "FileData.h"
#include "FileFilterIndex.h"
#include "Log.h"
#include "PowerSaver.h"
#include "Scripting.h"
#include "Sound.h"
#include "SystemData.h"
#include "CustomFeatures.h"
#include "CollectionSystemManager.h"
#include "components/ImageComponent.h"
#include "components/TextComponent.h"
#include <unordered_map>
#include <time.h>
#include "AudioManager.h"
#include "math/Vector2i.h"
#include "SystemConf.h"
#include "ImageIO.h"
#include "utils/Randomizer.h"
#include "Paths.h"
#include "ApiSystem.h"
#include "LocaleES.h"
#include "math/Misc.h"
#include <algorithm>
#include <cmath>

#define FADE_TIME					(500)
#define DATE_TIME_UPDATE_INTERVAL	(100)
#define STATIC_SCREENSAVER_POLL_INTERVAL	(100)

SystemScreenSaver::SystemScreenSaver(Window* window) :
	mVideoScreensaver(NULL),
	mImageScreensaver(NULL),
	mWindow(window),
	mGamesWithVideosLoaded(false),
	mGamesWithImagesLoaded(false),
	mState(STATE_INACTIVE),
	mOpacity(0.0f),
	mTimer(0),
	mSystemName(""),
	mGameName(""),
	mCurrentGame(NULL),
	mLoadingNext(false)
{

	mWindow->setScreenSaver(this);
	std::string path = getTitleFolder();
	if(!Utils::FileSystem::exists(path))
		Utils::FileSystem::createDirectory(path);
	
	mVideoChangeTime = 30000;
}

SystemScreenSaver::~SystemScreenSaver()
{
	// Delete subtitle file, if existing
	remove(getTitlePath().c_str());
	mCurrentGame = NULL;
}

bool SystemScreenSaver::allowSleep()
{
	return !isAttractMode() && !mVideoScreensaver && !mImageScreensaver;
}

bool SystemScreenSaver::isScreenSaverActive()
{
	return (mState != STATE_INACTIVE);
}

int SystemScreenSaver::getNextUpdateTimeout()
{
	// Fades and video require continuous rendering.
	if (mState != STATE_SCREENSAVER_ACTIVE || mVideoScreensaver)
		return 0;

	// Black/dim periodically wake for polling-based input such as lightguns.
	if (!mImageScreensaver)
		return STATIC_SCREENSAVER_POLL_INTERVAL;

	// Slideshow: wake for the next image change.
	int timeout = mVideoChangeTime - mTimer;
	if (timeout < 1)
		timeout = 1;

	// Without the clock, periodically wake for polling-based input.
	if (!Settings::getInstance()->getBool("ScreenSaverDateTime"))
		return std::min(timeout, STATIC_SCREENSAVER_POLL_INTERVAL);

	// Use the existing date/time update cadence.
	return std::min(timeout, DATE_TIME_UPDATE_INTERVAL);
}

static constexpr int attractActionDelayMs = 750;

static bool prepareAttractMode(Window* window, bool& dismissed)
{
	while (auto gui = window->peekGui())
	{
		if (gui == ViewController::get())
			return ViewController::get()->prepareForAttractMode(dismissed);

		// Stop if closing a menu opens a new one.
		int depth = window->getGuiStackSize();
		if (!gui->closeForScreenSaver() || window->getGuiStackSize() >= depth)
			break;
		dismissed = true;
	}

	return false;
}

void SystemScreenSaver::startScreenSaver()
{
	std::string screensaver_behavior = Settings::getInstance()->getString("ScreenSaverBehavior");

	const bool attractMode = screensaver_behavior == "attract mode";
	bool dismissed = false;
	bool waiting = attractMode && !prepareAttractMode(mWindow, dismissed);

	bool loadingNext = mLoadingNext;

	if (mState == STATE_INACTIVE)
		Scripting::fireEvent("screensaver-start", screensaver_behavior);

	stopScreenSaver();

	if (screensaver_behavior == "suspend")
	{
		if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::SUSPEND))
		{
			ApiSystem::getInstance()->suspend();

			mLoadingNext = false;
			mWindow->cancelScreenSaver();
			return;
		}
		else
			screensaver_behavior = "black";
	}

	if (!loadingNext && Settings::getInstance()->getBool("StopMusicOnScreenSaver"))
	{
		// Video audio shares the SDL mixer with music.
		if (screensaver_behavior == "random video" || attractMode)
			AudioManager::getInstance()->stopMusic(false);
		else
			AudioManager::getInstance()->deinit();
	}

	if (attractMode)
	{
		mState = STATE_ATTRACT;
		mTimer = dismissed ? attractActionDelayMs : 0;
		mAttractGames = 0;
		mAttractNextSystem.clear();
		mAttractWaiting = waiting;

		if (dismissed && !waiting)
		{
			auto controller = ViewController::get();
			if (controller->getViewMode() == ViewController::SYSTEM_SELECT)
			{
				auto next = SystemData::getRandomSystem(controller->getSelectedSystem(), true);
				if (next)
					mAttractNextSystem = next->getName();
			}
		}

		initAttractPrompt();
		PowerSaver::runningScreenSaver(true);
		return;
	}

	if (screensaver_behavior == "random video")
	{
		mVideoChangeTime = Settings::getInstance()->getInt("ScreenSaverSwapVideoTimeout");

		// Configure to fade out the windows, Skip Fading if Instant mode
		mState =  PowerSaver::getMode() == PowerSaver::INSTANT
					? STATE_SCREENSAVER_ACTIVE
					: STATE_FADE_OUT_WINDOW;
	
		if (mState == STATE_FADE_OUT_WINDOW)
		{
			mState = STATE_FADE_IN_VIDEO;
			mOpacity = 1.0f;
		}
		else
			mOpacity = 0.0f;
			
		std::string path;
		if (Settings::getInstance()->getBool("SlideshowScreenSaverCustomVideoSource"))
		{
			path = pickRandomCustomImage(true);
			// Custom images are not tied to the game list
			mCurrentGame = NULL;
		}
		else
		{
			// Load a random video
			path = pickRandomGameMedia(true);

			int retry = 10;
			while (retry > 0 && !Utils::FileSystem::exists(path))
			{
				retry--;
				path = pickRandomGameMedia(true);
			}
		}

		if (!path.empty() && Utils::FileSystem::exists(path))
		{
			LOG(LogDebug) << "VideoScreenSaver::startScreenSaver " << path.c_str() << " (remaining: " << countGameListNodes(true) << ")";

			mVideoScreensaver = std::make_shared<VideoScreenSaver>(mWindow, this);
			mVideoScreensaver->setGame(mCurrentGame);
			mVideoScreensaver->setVideo(path);

			if (mCurrentGame)
				Scripting::fireEvent("game-selected", mCurrentGame->getSystem()->getName(), mCurrentGame->getPath(), mCurrentGame->getName());

			PowerSaver::runningScreenSaver(true);
			mTimer = 0;
			return;
		}
	}
	else if (screensaver_behavior == "slideshow")
	{
		mVideoChangeTime = Settings::getInstance()->getInt("ScreenSaverSwapImageTimeout");

		// Configure to fade out the windows, Skip Fading if Instant mode
		mState = PowerSaver::getMode() == PowerSaver::INSTANT
			? STATE_SCREENSAVER_ACTIVE
			: STATE_FADE_OUT_WINDOW;

		if (mState == STATE_FADE_OUT_WINDOW)
		{
			mState = STATE_FADE_IN_VIDEO;
			mOpacity = 1.0f;
		}
		else
			mOpacity = 0.0f;

		// Load a random image
		std::string path;
		if (Settings::getInstance()->getBool("SlideshowScreenSaverCustomImageSource"))
		{
			path = pickRandomCustomImage();
			// Custom images are not tied to the game list
			mCurrentGame = NULL;
		}
		else
			path = pickRandomGameMedia();

		if (!path.empty() && Utils::FileSystem::exists(path))
		{
			LOG(LogDebug) << "ImageScreenSaver::startScreenSaver " << path.c_str() << " (remaining: " << countGameListNodes(false) << ")";

			mImageScreensaver = std::make_shared<ImageScreenSaver>(mWindow);
			mImageScreensaver->setGame(mCurrentGame);
			mImageScreensaver->setImage(path);

			if (mCurrentGame)
				Scripting::fireEvent("game-selected", mCurrentGame->getSystem()->getName(), mCurrentGame->getPath(), mCurrentGame->getName());

			PowerSaver::runningScreenSaver(true);
			mTimer = 0;
			return;
		}	
	}

	// No videos. Just use a standard screensaver
	mState = STATE_SCREENSAVER_ACTIVE;
	mCurrentGame = NULL;
}

void SystemScreenSaver::stopScreenSaver()
{
	bool isExitingScreenSaver = !mLoadingNext;
	bool wasAttractMode = isAttractMode();

	if (mLoadingNext)
		mFadingImageScreensaver = mImageScreensaver;
	else
		mFadingImageScreensaver = nullptr;

	// so that we stop the background audio next time, unless we're restarting the screensaver
	mLoadingNext = false;

	mVideoScreensaver = nullptr;
	mImageScreensaver = nullptr;

	if(isExitingScreenSaver && mState != STATE_INACTIVE) {
	  Scripting::fireEvent("screensaver-stop");

	  // the screensaver fired game-selected for its own games, so tell the listeners what is selected again
	  auto state = ViewController::get()->getState();
	  if (state.viewing == ViewController::GAME_LIST)
	  {
		  auto view = ViewController::get()->getGameListView(state.getSystem(), false);
		  FileData* cursor = view ? view->getCursor() : nullptr;
		  if (cursor != nullptr)
			  Scripting::fireEvent("game-selected", cursor->getSourceFileData()->getSystem()->getName(), cursor->getPath(), cursor->getName());
	  }
	  else if (state.viewing == ViewController::SYSTEM_SELECT)
		  Scripting::fireEvent("system-selected", ViewController::get()->getSelectedSystem()->getName());
	}

	mAttractPrompt.reset();

	// we need this to loop through different videos
	mState = STATE_INACTIVE;
	PowerSaver::runningScreenSaver(false);

	// Exiting screen saver -> Restore sound
	if (isExitingScreenSaver && Settings::getInstance()->getBool("StopMusicOnScreenSaver"))
	{
		AudioManager::getInstance()->init();

		if (Settings::getInstance()->getBool("audio.bgmusic"))
		{
			if (ViewController::get()->getState().viewing == ViewController::GAME_LIST || ViewController::get()->getState().viewing == ViewController::SYSTEM_SELECT)
			{
				auto system = wasAttractMode ? ViewController::get()->getSelectedSystem() : ViewController::get()->getState().getSystem();
				if (system)
					AudioManager::getInstance()->changePlaylist(system->getTheme(), true);
			}
			else
				AudioManager::getInstance()->playRandomMusic();
		}
	}
}

void SystemScreenSaver::renderScreenSaver()
{
	Transform4x4f transform = Transform4x4f::Identity();
	
	if (mAttractPrompt)
		mAttractPrompt->render(transform);
	else if (mVideoScreensaver)
	{
		// Render black background
		Renderer::setMatrix(Transform4x4f::Identity());
		Renderer::drawRect(0.0f, 0.0f, Renderer::getScreenWidth(), Renderer::getScreenHeight(), 0x000000FF, 0x000000FF);

		// Only render the video if the state requires it
		if ((int)mState >= STATE_FADE_IN_VIDEO)
		{
			unsigned int opacity = 255 - (unsigned char)(mOpacity * 255);

			mVideoScreensaver->setOpacity(opacity);
			mVideoScreensaver->render(transform);
		}
	}
	else if (mImageScreensaver)
	{
		// Render black background
		Renderer::setMatrix(transform);
		Renderer::drawRect(0.0f, 0.0f, Renderer::getScreenWidth(), Renderer::getScreenHeight(), 0x000000FF);

		if (mFadingImageScreensaver != nullptr)		
			mFadingImageScreensaver->render(transform);

		// Only render the video if the state requires it
		if ((int)mState >= STATE_FADE_IN_VIDEO)
		{			
			if (mImageScreensaver->hasImage())
			{
				unsigned int opacity = 255 - (unsigned char)(mOpacity * 255);
													
				Renderer::setMatrix(transform);
				Renderer::drawRect(0.0f, 0.0f, Renderer::getScreenWidth(), Renderer::getScreenHeight(), 0x00000000 | opacity);
				mImageScreensaver->setOpacity(opacity);
				mImageScreensaver->render(transform);
			}
		}
	}
	else if (mState != STATE_INACTIVE)
	{
		std::string screensaver_behavior = Settings::getInstance()->getString("ScreenSaverBehavior");

		Renderer::setMatrix(Transform4x4f::Identity());
		unsigned char color = screensaver_behavior == "dim" ? 0x000000A0 : 0x000000FF;
		Renderer::drawRect(0.0f, 0.0f, Renderer::getScreenWidth(), Renderer::getScreenHeight(), color, color);
	}
}

unsigned long SystemScreenSaver::countGameListNodes(bool video)
{
	if (video && mGamesWithVideosLoaded)
		return mGamesWithVideos.size();

	if (!video && mGamesWithImagesLoaded)
		return mGamesWithImages.size();

	unsigned long nodeCount = 0;

	if (video)
	{
		mGamesWithVideosLoaded = true;
		mGamesWithVideos.clear();
	}
	else
	{
		mGamesWithImagesLoaded = true;
		mGamesWithImages.clear();
	}

	std::unordered_set<FileData*> seen;

	auto addGame = [this, video, &seen, &nodeCount](FileData* game)
	{
		if (!seen.insert(game).second)
			return;

		if (video && !game->getVideoPath().empty())
		{
			mGamesWithVideos.push_back(game);
			nodeCount++;
		}
		else if (!video && !game->getImagePath().empty())
		{
			mGamesWithImages.push_back(game);
			nodeCount++;
		}
	};

	// Optionally restrict the screensaver to the games of a single collection (favorites, auto or custom)
	SystemData* collection = getSourceCollection();
	if (collection != nullptr)
	{
		for (auto entry : collection->getRootFolder()->getFilesRecursive(GAME, true))
		{
			// Collection entries are CollectionFileData wrappers : keep the real game so launching and the gamelist cursor work
			FileData* game = entry->getSourceFileData();
			if (game == nullptr)
				continue;

			SystemData* system = game->getSystem();
			if (system == nullptr || !system->isGameSystem() || system->hasPlatformId(PlatformIds::IMAGEVIEWER) || system->hasPlatformId(PlatformIds::PLATFORM_IGNORE))
				continue;

			addGame(game);
		}

		if (nodeCount == 0)
			LOG(LogWarning) << "SystemScreenSaver : collection \"" << collection->getName() << "\" has no game with " << (video ? "a video" : "an image") << ", nothing to show";

		return nodeCount;
	}

	for (auto system : SystemData::sSystemVector)
	{
		// We only want nodes from game systems that are not collections
		if (!system->isGameSystem() || system->isCollection() || system->hasPlatformId(PlatformIds::IMAGEVIEWER) || system->hasPlatformId(PlatformIds::PLATFORM_IGNORE))
			continue;

		for (auto game : system->getRootFolder()->getFilesRecursive(GAME, true))
			addGame(game);
	}

	return nodeCount;
}

SystemData* SystemScreenSaver::getSourceCollection()
{
	std::string name = Settings::getInstance()->getString("ScreenSaverCollection");
	if (name.empty() || name == "all")
		return nullptr;

	auto findEnabled = [&name](const std::map<std::string, CollectionSystemData>& collections) -> SystemData*
	{
		auto it = collections.find(name);
		if (it == collections.cend() || !it->second.isEnabled || it->second.system == nullptr)
			return nullptr;

		return it->second.system;
	};

	SystemData* system = findEnabled(CollectionSystemManager::get()->getAutoCollectionSystems());
	if (system == nullptr)
		system = findEnabled(CollectionSystemManager::get()->getCustomCollectionSystems());

	if (system == nullptr)
		LOG(LogWarning) << "SystemScreenSaver : collection \"" << name << "\" is not enabled or does not exist, falling back to all games";

	return system;
}

std::string  SystemScreenSaver::selectGameMedia(FileData* game, bool video)
{
	std::string path = video ? game->getVideoPath() : game->getImagePath();
	if (!Utils::FileSystem::exists(path))
		return "";

	mSystemName = game->getSourceFileData()->getSystem()->getFullName();
	mGameName = game->getSourceFileData()->getSystem()->getName();
	mCurrentGame = game;

#ifdef _RPI_
	if (Settings::getInstance()->getBool("ScreenSaverOmxPlayer"))
	{
		if (Settings::getInstance()->getString("ScreenSaverGameInfo") != "never" && video)
		{
			std::string path = getTitleFolder();
			if (!Utils::FileSystem::exists(path))
				Utils::FileSystem::createDirectory(path);

			writeSubtitle(mGameName.c_str(), mSystemName.c_str(), (Settings::getInstance()->getString("ScreenSaverGameInfo") == "always"));
		}
	}
#endif

	return path;
}

std::string SystemScreenSaver::pickRandomGameMedia(bool video)
{
	mCurrentGame = nullptr;

	int count = countGameListNodes(video);
	if (count == 0)
		return "";

	std::vector<FileData*>* games = video ? &mGamesWithVideos : &mGamesWithImages;

	int index = Randomizer::random(count) % count;

	while (!games->empty())
	{
		auto path = selectGameMedia(games->at(index), video);
		games->erase(games->begin() + index);

		if (!path.empty())
		{
			if (games->empty())
			{
				(video ? mGamesWithVideosLoaded : mGamesWithImagesLoaded) = false;
				if (video)
					LOG(LogDebug) << "VideoScreenSaver::pickRandomGameMedia - All videos used, resetting list.";
				else
					LOG(LogDebug) << "ImageScreenSaver::pickRandomGameMedia - All images used, resetting list.";
			}
			return path;
		}

		// move index one step backward with wrap-around
		index = (index + games->size() - 1) % games->size();
	}

	return "";
}

std::string SystemScreenSaver::pickRandomCustomImage(bool video)
{
	std::string path;

	std::string imageDir = Settings::getInstance()->getString(video ? "SlideshowScreenSaverVideoDir" : "SlideshowScreenSaverImageDir");
	if (imageDir.empty())
		imageDir = Paths::getScreenShotPath();

	if (Utils::FileSystem::isDirectory(imageDir))
	{
		std::string                   imageFilter = Settings::getInstance()->getString(video ? "SlideshowScreenSaverVideoFilter" : "SlideshowScreenSaverImageFilter");
		std::vector<std::string>      matchingFiles;
		Utils::FileSystem::stringList dirContent  = Utils::FileSystem::getDirContent(imageDir, Settings::getInstance()->getBool(video ? "SlideshowScreenSaverVideoRecurse" : "SlideshowScreenSaverRecurse"));

		for(Utils::FileSystem::stringList::const_iterator it = dirContent.cbegin(); it != dirContent.cend(); ++it)
		{
			if (Utils::FileSystem::isRegularFile(*it))
			{
				// If the image filter is empty, or the file extension is in the filter string,
				//  add it to the matching files list
				if ((imageFilter.length() <= 0) ||
					(imageFilter.find(Utils::FileSystem::getExtension(*it)) != std::string::npos))
				{
					matchingFiles.push_back(*it);
				}
			}
		}

		int fileCount = (int)matchingFiles.size();
		if (fileCount > 0)
		{
			// get a random index in the range 0 to fileCount (exclusive)
			int randomIndex = Randomizer::random(fileCount); // rand() % fileCount;
			path = matchingFiles[randomIndex];
		}
		else
		{
			LOG(LogError) << "Slideshow Screensaver - No image files found\n";
		}
	}
	else
	{
		LOG(LogError) << "Slideshow Screensaver - Image directory does not exist: " << imageDir << "\n";
	}

	return path;
}

void SystemScreenSaver::initAttractPrompt()
{
	float w = Renderer::getScreenWidth(), h = Renderer::getScreenHeight();
	int fontSize = (int)(h * 0.06f);
	auto font = Font::get(fontSize, ThemeData::getMenuTheme()->Title.font->getPath());
	// Size both prompts to fit the longer one.
	float width = std::max(font->sizeText(_("ATTRACT MODE")).x(), font->sizeText(_("PRESS ANY BUTTON")).x());
	float maxWidth = w * 0.5f;
	if (width > maxWidth)
		font = Font::get(std::max(1, (int)(fontSize * maxWidth / width)), font->getPath());
	mAttractPrompt = std::make_unique<TextComponent>(mWindow, _("ATTRACT MODE"), font, 0xFFDD00FF, ALIGN_CENTER);
	mAttractPrompt->setSize(w, 0);
	mAttractPrompt->setOrigin(0.5f, 0.5f);
	mAttractPrompt->setPosition(w * 0.5f, h * 0.89f);
	mAttractPrompt->setGlowColor(0x000000FF);
	mAttractPrompt->setGlowSize(std::max(1, (int)(h / 480)));
	mAttractPrompt->setOpacity(0);
	mPromptTime = 0;
}

void SystemScreenSaver::updateAttractPrompt(int deltaTime)
{
	constexpr int pulseMs = 2500;
	constexpr int messageMs = pulseMs + 500;
	int previous = mPromptTime;
	mPromptTime = (mPromptTime + deltaTime) % (2 * messageMs);
	if (previous / messageMs != mPromptTime / messageMs)
		mAttractPrompt->setText(mPromptTime < messageMs ? _("ATTRACT MODE") : _("PRESS ANY BUTTON"));

	int elapsed = mPromptTime % messageMs;
	mAttractPrompt->setOpacity(elapsed < pulseMs ?
		(unsigned char)(127.5 * (1 - std::cos(2 * ES_PI * elapsed / pulseMs))) : 0);
}

void SystemScreenSaver::updateAttractMode(int deltaTime)
{
	updateAttractPrompt(deltaTime);

	auto controller = ViewController::get();
	if (!controller || mWindow->peekGui() != controller || controller->isAnimationPlaying(0))
		return;

	// A loading screen can close on its own. Leave other menus alone.
	if (mAttractWaiting)
	{
		if (!controller->isLibraryViewActive())
			return;

		mAttractWaiting = false;
		mWindow->resumeGuiAfterScreenSaver();
		mTimer = attractActionDelayMs;
		return;
	}

	auto mode = controller->getViewMode();
	// Start the wait when the carousel stops.
	if (mTimer > 0 && mode == ViewController::SYSTEM_SELECT && controller->getSystemListView()->isSystemTransitionPlaying())
		return;

	mTimer = std::max(0, mTimer - deltaTime);
	if (mTimer > 0 || !controller->isLibraryViewActive())
		return;

	auto system = controller->getSelectedSystem();
	if (!system)
		return;

	if (mode == ViewController::SYSTEM_SELECT)
	{
		if (!mAttractNextSystem.empty())
		{
			auto next = SystemData::getSystem(mAttractNextSystem);
			mAttractNextSystem.clear();
			if (next && next->isVisible())
			{
				controller->getSystemListView()->goToSystem(next, true);
				mTimer = attractActionDelayMs;
				return;
			}
		}

		controller->goToGameList(system);
		mTimer = attractActionDelayMs;
		return;
	}

	auto view = controller->getGameListView(system, false);
	if (!view)
		return;

	int limit = Settings::getInstance()->getInt("AttractSystemGames");
	mTimer = 1000 * Settings::getInstance()->getInt("AttractGameInterval");
	const bool atLimit = mAttractGames >= limit;
	auto game = atLimit ? nullptr : view->pickRandomGame(true);
	auto cursor = view->getCursor();
	const bool onGame = cursor && cursor->getType() == GAME;
	if (atLimit || (!game && !onGame))
	{
		mAttractGames = 0;
		if (auto next = SystemData::getRandomSystem(system, true))
		{
			mAttractNextSystem = next->getName();
			controller->goToSystemView(system);
			mTimer = attractActionDelayMs;
			return;
		}

		// Keep cycling here if no other system is available.
		if (atLimit)
			game = view->pickRandomGame(true);
	}

	if (game)
		view->setRandomGameCursor(game);
	if (game || onGame)
		mAttractGames++;
}

void SystemScreenSaver::update(int deltaTime)
{
	if (isAttractMode())
	{
		updateAttractMode(deltaTime);
		return;
	}

	// Use this to update the fade value for the current fade stage
	if (mState == STATE_FADE_OUT_WINDOW)
	{
		mOpacity += (float)deltaTime / FADE_TIME;
		if (mOpacity >= 1.0f)
		{
			mOpacity = 1.0f;

			// Update to the next state
			mState = STATE_FADE_IN_VIDEO;			
		}
	}
	else if (mState == STATE_FADE_IN_VIDEO)
	{
		mOpacity -= (float)deltaTime / FADE_TIME;
		if (mOpacity <= 0.0f)
		{
			mOpacity = 0.0f;
			// Update to the next state
			mState = STATE_SCREENSAVER_ACTIVE;
			mFadingImageScreensaver = nullptr;
		}
	}
	else if (mState == STATE_SCREENSAVER_ACTIVE)
	{
		// Update the timer that swaps the videos
		mTimer += deltaTime;
		if (mTimer >= mVideoChangeTime)
			nextVideo();
	}

	// If we have a loaded video then update it
	if (mVideoScreensaver)
		mVideoScreensaver->update(deltaTime);

	if (mImageScreensaver)
		mImageScreensaver->update(deltaTime);
}

void SystemScreenSaver::nextVideo() 
{
	mLoadingNext = true;
	startScreenSaver();
}

FileData* SystemScreenSaver::getCurrentGame()
{
	return mCurrentGame;
}

void SystemScreenSaver::launchGame()
{
	if (mCurrentGame != NULL)
	{
		// launching Game
		auto view = ViewController::get()->getGameListView(mCurrentGame->getSystem(), false);
		if (view != nullptr)
			view->setCursor(mCurrentGame);

		if (Settings::getInstance()->getBool("ScreenSaverControls") && !mCurrentGame->isRemote())
			mCurrentGame->launchGame(mWindow);
		else
			ViewController::get()->goToGameList(mCurrentGame->getSystem());
	}
}


// ------------------------------------------------------------------------------------------------------------------------
// GAME SCREEN SAVER BASE CLASS
// ------------------------------------------------------------------------------------------------------------------------

GameScreenSaverBase::GameScreenSaverBase(Window* window) : GuiComponent(window),
	mViewport(0, 0, Renderer::getScreenWidth(), Renderer::getScreenHeight())
{
	mDecoration = nullptr;
	mMarquee = nullptr;
	mLabelGame = nullptr;
	mLabelSystem = nullptr;
	mLabelDate = nullptr;
	mLabelTime = nullptr;
	mDateTimeUpdateAccumulator = 0;
	mDateTimeLastUpdate = 0;

	if (Settings::getInstance()->getBool("ScreenSaverDateTime"))
	{
		auto ph = ThemeData::getMenuTheme()->Text.font->getPath();
		auto sz = mViewport.h / 16.f;
		auto margin = sz / 2.f;
		auto font = Font::get(sz, ph);
		int fh = font->getLetterHeight();

		mLabelDate = new TextComponent(mWindow);
		mLabelDate->setPosition(mViewport.x + margin, mViewport.y + margin);
		mLabelDate->setSize(mViewport.w, sz * 0.66);
		mLabelDate->setHorizontalAlignment(ALIGN_LEFT);
		mLabelDate->setVerticalAlignment(ALIGN_CENTER);
		mLabelDate->setColor(0xD0D0D0FF);
		mLabelDate->setGlowColor(0x00000060);
		mLabelDate->setGlowSize(2);
		mLabelDate->setFont(ph, sz * 0.66);

		mLabelTime = new TextComponent(mWindow);
		mLabelTime->setPosition(mViewport.x + margin, mViewport.y + margin + mLabelDate->getSize().y() * 1.3f);
		mLabelTime->setSize(mViewport.w, fh);
		mLabelTime->setHorizontalAlignment(ALIGN_LEFT);
		mLabelTime->setVerticalAlignment(ALIGN_CENTER);
		mLabelTime->setColor(0xFFFFFFFF);
		mLabelTime->setGlowColor(0x00000040);
		mLabelTime->setGlowSize(3);
		mLabelTime->setFont(font);
	}
}

GameScreenSaverBase::~GameScreenSaverBase()
{
	if (mMarquee != nullptr)
	{
		delete mMarquee;
		mMarquee = nullptr;
	}

	if (mDecoration != nullptr)
	{
		delete mDecoration;
		mDecoration = nullptr;
	}

	if (mLabelGame != nullptr)
	{
		delete mLabelGame;
		mLabelGame = nullptr;
	}

	if (mLabelSystem != nullptr)
	{
		delete mLabelSystem;
		mLabelSystem = nullptr;
	}

	if (mLabelDate != nullptr)
	{
		delete mLabelDate;
		mLabelDate = nullptr;
	}

	if (mLabelTime != nullptr)
	{
		delete mLabelTime;
		mLabelTime = nullptr;
	}
}

#include "guis/GuiMenu.h"
#include <rapidjson/document.h>
#include <rapidjson/error/en.h>
#include <rapidjson/filereadstream.h>

void GameScreenSaverBase::setGame(FileData* game)
{	
	if (mLabelGame != nullptr)
	{
		delete mLabelGame;
		mLabelGame = nullptr;
	}

	if (mLabelSystem != nullptr)
	{
		delete mLabelSystem;
		mLabelSystem = nullptr;
	}

	if (mMarquee != nullptr)
	{
		delete mMarquee;
		mMarquee = nullptr;
	}

	if (mDecoration != nullptr)
	{
		delete mDecoration;
		mDecoration = nullptr;
	}

	if (game == nullptr)
		return;

	mViewport = Renderer::Rect(0, 0, Renderer::getScreenWidth(), Renderer::getScreenHeight());

	std::string decos = Settings::getInstance()->getString("ScreenSaverDecorations");

	// Only draw a decoration if the game would actually run with one :
	// the effective bezel setting (game > system > global) must not be "none",
	// and the game's emulator/core must support bezels. With es_features loaded, bezel support
	// is the "bezel" shared feature attached to the emulator/core (the per-system DECORATIONS menu
	// uses the same source) ; without it, fall back to the legacy "decoration" feature flag.
	if (decos != "none")
	{
		bool bezelSupported = CustomFeatures::FeaturesLoaded
			? game->getSourceFileData()->getSystem()->getCustomFeatures(game->getEmulator(), game->getCore()).hasFeature("bezel")
			: game->isFeatureSupported(EmulatorFeatures::decoration);

		if (!bezelSupported || game->getCurrentGameSetting("bezel") == "none")
			decos = "none";
	}

#ifdef _RPI_
	if (!Settings::getInstance()->getBool("ScreenSaverOmxPlayer"))
#endif
	if (decos != "none")
	{
		auto sets = ApiSystem::getInstance()->getDecorationsSets(game->getSystem());
		int setId = Randomizer::random(sets.size()); // (int)(((float)rand() / float(RAND_MAX)) * (float)sets.size());

		if (decos == "systems")
		{
			std::string bezel = SystemConf::getInstance()->get("global.bezel");

			bool found = false;

			if (bezel != "default" && Utils::String::startsWith(bezel, "default"))
			{
				for (int i = 0; i < sets.size(); i++)
				{
					if (sets[i].name == bezel && Utils::FileSystem::exists(sets[i].path + "/systems") && !sets[i].imageUrl.empty())
					{
						found = true;
						setId = i;
						break;
					}
				}
			}

			if (!found)
			{
				for (int i = 0; i < sets.size(); i++)
				{
					if (sets[i].name == "default")
					{
						found = true;
						setId = i;
						break;
					}
				}
			}

			if (!found)
			{
				for (int i = 0; i < sets.size(); i++)
				{
					if (sets[i].name == "default_unglazed")
					{
						found = true;
						setId = i;
						break;
					}
				}
			}
		}

		if (setId >= 0 && setId < sets.size() && Utils::FileSystem::exists(sets[setId].imageUrl))
		{
			std::string infoFile = Utils::String::replace(sets[setId].imageUrl, ".png", ".info");
			if (Utils::FileSystem::exists(infoFile))
			{
				FILE* fp = fopen(infoFile.c_str(), "r"); // non-Windows use "r"
				if (fp)
				{
					char readBuffer[65536];
					rapidjson::FileReadStream is(fp, readBuffer, sizeof(readBuffer));
					rapidjson::Document doc;
					doc.ParseStream(is);

					if (!doc.HasParseError())
					{
						if (doc.HasMember("top") && doc.HasMember("left") && doc.HasMember("bottom") && doc.HasMember("right") && doc.HasMember("width") && doc.HasMember("height"))
						{
							auto width = doc["width"].GetInt();
							auto height = doc["height"].GetInt();
							if (width > 0 && height > 0)
							{
								Vector2i sz = ImageIO::adjustPictureSize(Vector2i(width, height), Vector2i(Renderer::getScreenWidth(), Renderer::getScreenHeight()));

								float px = (float) sz.x() / (float)width;
								float py = (float) sz.y() / (float)height;

								float dx = (Renderer::getScreenWidth() - sz.x()) / 2.0;
								float dy = (Renderer::getScreenHeight() - sz.y()) / 2.0;

								auto top = doc["top"].GetInt();
								auto left = doc["left"].GetInt();
								auto bottom = doc["bottom"].GetInt();
								auto right = doc["right"].GetInt();

								mViewport = Renderer::Rect(dx + left * px, dy + top * py, (width - right - left) * px, (height - bottom - top) * py);
							}
						}
					}

					fclose(fp);
				}
			}

			if (!Renderer::isVerticalScreen())
			{
				mDecoration = new ImageComponent(mWindow, true);
				mDecoration->setImage(sets[setId].imageUrl);
				mDecoration->setOrigin(0.5f, 0.5f);
				mDecoration->setPosition(Renderer::getScreenWidth() / 2.0f, (float)Renderer::getScreenHeight() / 2.0f);
				mDecoration->setMaxSize((float)Renderer::getScreenWidth() * Renderer::getScreenProportion(), (float)Renderer::getScreenHeight());
			}
		}
	}

	if (!Settings::getInstance()->getBool("SlideshowScreenSaverGameName"))
		return;

	if (Settings::getInstance()->getBool("ScreenSaverMarquee") && Utils::FileSystem::exists(game->getMarqueePath()))
	{
		mMarquee = new ImageComponent(mWindow, true);
		mMarquee->setImage(game->getMarqueePath());
		mMarquee->setOrigin(0.5f, 0.5f);
		mMarquee->setPosition(mViewport.x + mViewport.w * 0.50f, mViewport.y + mViewport.h * 0.16f);
		mMarquee->setMaxSize((float)mViewport.w * 0.40f, (float)mViewport.h * 0.22f);
	}
	
	auto ph = ThemeData::getMenuTheme()->Text.font->getPath();
	auto sz = mViewport.h / 16.f;
	auto font = Font::get(sz, ph);

	int h = mViewport.h / 4.0f;
	int fh = font->getLetterHeight();

	mLabelGame = new TextComponent(mWindow);
	mLabelGame->setPosition(mViewport.x, mViewport.y + mViewport.h - h - fh / 2);
	mLabelGame->setSize(mViewport.w, h - fh / 2);
	mLabelGame->setHorizontalAlignment(ALIGN_CENTER);
	mLabelGame->setVerticalAlignment(ALIGN_CENTER);
	mLabelGame->setColor(0xFFFFFFFF);
	mLabelGame->setGlowColor(0x00000040);
	mLabelGame->setGlowSize(3);
	mLabelGame->setFont(font);
	mLabelGame->setText(game->getName());

	mLabelSystem = new TextComponent(mWindow);
	mLabelSystem->setPosition(mViewport.x, mViewport.y + mViewport.h - h + fh / 2);
	mLabelSystem->setSize(mViewport.w, h + fh / 2);
	mLabelSystem->setHorizontalAlignment(ALIGN_CENTER);
	mLabelSystem->setVerticalAlignment(ALIGN_CENTER);
	mLabelSystem->setColor(0xD0D0D0FF);
	mLabelSystem->setGlowColor(0x00000060);
	mLabelSystem->setGlowSize(2);
	mLabelSystem->setFont(ph, sz * 0.66);
	mLabelSystem->setText(game->getSystem()->getFullName());
}

void GameScreenSaverBase::render(const Transform4x4f& transform)
{
	if (mMarquee)
	{
		mMarquee->setOpacity(mOpacity);
		mMarquee->render(transform);
	}
	else if (mLabelGame)
	{
		mLabelGame->setOpacity(mOpacity);
		mLabelGame->render(transform);
	}

	if (mDecoration == nullptr || Settings::getInstance()->getString("ScreenSaverDecorations") != "systems")
	if (mLabelSystem)
	{
		mLabelSystem->setOpacity(mOpacity);
		mLabelSystem->render(transform);
	}

	if (mDecoration)
	{
		mDecoration->setOpacity(mOpacity);
		mDecoration->render(transform);
	}

	if (mLabelDate)
	{
		mLabelDate->setOpacity(255);
		mLabelDate->render(transform);
	}

	if (mLabelTime)
	{
		mLabelTime->setOpacity(255);
		mLabelTime->render(transform);
	}
}

void GameScreenSaverBase::update(int deltaTime)
{
	GuiComponent::update(deltaTime);

	if (Settings::getInstance()->getBool("ScreenSaverDateTime"))
	{
		mDateTimeUpdateAccumulator += deltaTime;
		if (mDateTimeUpdateAccumulator >= DATE_TIME_UPDATE_INTERVAL)
		{
			mDateTimeUpdateAccumulator -= DATE_TIME_UPDATE_INTERVAL;

			time_t now = time(NULL);
			if (now != mDateTimeLastUpdate)
			{
				mDateTimeLastUpdate = now;

				struct tm* timeinfo = localtime(&now);

				const std::string& dateFormat = Settings::getInstance()->getString("ScreenSaverDateFormat");
				const std::string& timeFormat = Settings::getInstance()->getString("ScreenSaverTimeFormat");
				const std::string* dateFormatPtr = &dateFormat;

				std::string modifiedDateFormat;
				std::string language = SystemConf::getInstance()->get("system.language");
				if (language == "ko_KR")	// fix Korean string
				{
					if (dateFormat == "%A, %B %d")
						modifiedDateFormat = std::string("%A, %B %d일");
					else if (dateFormat == "%b %d, %Y")
						modifiedDateFormat = std::string("%b %d일, %Y년");
				}
				if (!modifiedDateFormat.empty()) {
					dateFormatPtr = &modifiedDateFormat;
				}

				char dateBuffer[64];
				char timeBuffer[64];
				strftime(dateBuffer, sizeof(dateBuffer), dateFormatPtr->c_str(), timeinfo);
				strftime(timeBuffer, sizeof(timeBuffer), timeFormat.c_str(), timeinfo);

				if (mLabelDate)
					mLabelDate->setText(std::string(dateBuffer));

				if (mLabelTime)
					mLabelTime->setText(std::string(timeBuffer));
			}
		}
	}
}

void GameScreenSaverBase::setOpacity(unsigned char opacity)
{
	mOpacity = opacity;
}


// ------------------------------------------------------------------------------------------------------------------------
// IMAGE SCREEN SAVER CLASS
// ------------------------------------------------------------------------------------------------------------------------

ImageScreenSaver::ImageScreenSaver(Window* window) : GameScreenSaverBase(window)
{
	mImage = nullptr;
}

ImageScreenSaver::~ImageScreenSaver()
{
	if (mImage != nullptr)
		delete mImage;
}

void ImageScreenSaver::setImage(const std::string path)
{
	if (mImage == nullptr)
	{
		mImage = new ImageComponent(mWindow, true);
		mImage->setOrigin(0.5f, 0.5f);
		mImage->setPosition(mViewport.x + mViewport.w / 2.0f, mViewport.y + mViewport.h / 2.0f);

		if (Settings::getInstance()->getBool("SlideshowScreenSaverStretch"))
			mImage->setMinSize((float)mViewport.w, (float)mViewport.h);
		else
			mImage->setMaxSize((float)mViewport.w, (float)mViewport.h);
	}

	mImage->setImage(path);
}

bool ImageScreenSaver::hasImage()
{
	return mImage != nullptr && mImage->hasImage();
}

void ImageScreenSaver::render(const Transform4x4f& transform)
{
	if (mImage)
	{
		mImage->setOpacity(mOpacity);

		Renderer::pushClipRect(Vector2i(mViewport.x, mViewport.y), Vector2i(mViewport.w, mViewport.h));
		mImage->render(transform);
		Renderer::popClipRect();
	}

	GameScreenSaverBase::render(transform);
}

// ------------------------------------------------------------------------------------------------------------------------
// VIDEO SCREEN SAVER CLASS
// ------------------------------------------------------------------------------------------------------------------------

VideoScreenSaver::VideoScreenSaver(Window* window, SystemScreenSaver* systemScreenSaver) : GameScreenSaverBase(window)
{
	mSystemScreenSaver = systemScreenSaver;
	mVideo = nullptr;
	mTime = 0;
	mFade = 1.0;
}

VideoScreenSaver::~VideoScreenSaver()
{
	if (mVideo != nullptr)
		delete mVideo;
}

void VideoScreenSaver::setVideo(const std::string path)
{
	if (mVideo == nullptr)
	{
#ifdef _RPI_
		// Create the correct type of video component
		if (Settings::getInstance()->getBool("ScreenSaverOmxPlayer"))
			mVideo = new VideoPlayerComponent(mWindow, getTitlePath());
		else
#endif
		mVideo = new VideoFFmpegComponent(mWindow);

		mVideo->setRoundCorners(0);
		mVideo->topWindow(true);
		mVideo->setOrigin(0.5f, 0.5f);
		
		mVideo->setPosition(mViewport.x + mViewport.w / 2.0f, mViewport.y + mViewport.h / 2.0f);

		if (Settings::getInstance()->getBool("StretchVideoOnScreenSaver"))
			mVideo->setMinSize((float)mViewport.w, (float)mViewport.h);
		else
			mVideo->setMaxSize((float)mViewport.w, (float)mViewport.h);

		mVideo->setVideo(path);
		mVideo->setScreensaverMode(true);
		mVideo->onShow();

		if (mSystemScreenSaver != nullptr)
		{
			mVideo->setOnVideoEnded([&]() 
			{ 				
				auto ss = mSystemScreenSaver;
				mWindow->postToUiThread([ss]() { ss->nextVideo(); });
				return false; 
			});
		}
	}

	mFade = 1.0;
	mTime = 0;
	mVideo->setVideo(path);
}

#define SUBTITLE_DURATION 4000
#define SUBTITLE_FADE 150

void VideoScreenSaver::render(const Transform4x4f& transform)
{	
	if (mVideo)
	{		
		mVideo->setOpacity(mOpacity);

		Renderer::pushClipRect(Vector2i(mViewport.x, mViewport.y), Vector2i(mViewport.w, mViewport.h));
		mVideo->render(transform);
		Renderer::popClipRect();
	}

#ifdef _RPI_
	if (Settings::getInstance()->getBool("ScreenSaverOmxPlayer"))
		return;
#endif

	if (Settings::getInstance()->getString("ScreenSaverGameInfo") != "never")
	{
		if (mMarquee && mFade != 0)
		{
			mMarquee->setOpacity(mOpacity * mFade);
			mMarquee->render(transform);
		}
		else if (mLabelGame && mFade != 0)
		{
			mLabelGame->setOpacity(mOpacity * mFade);
			mLabelGame->render(transform);
		}

		if (mDecoration == nullptr || Settings::getInstance()->getString("ScreenSaverDecorations") != "systems")
		if (mLabelSystem && mFade != 0)
		{
			mLabelSystem->setOpacity(mOpacity * mFade);
			mLabelSystem->render(transform);
		}
	}
	
	if (mDecoration)
	{
		mDecoration->setOpacity(mOpacity);
		mDecoration->render(transform);		
	}

	if (mLabelDate)
	{
		mLabelDate->setOpacity(255);
		mLabelDate->render(transform);
	}

	if (mLabelTime)
	{
		mLabelTime->setOpacity(255);
		mLabelTime->render(transform);
	}

	if (Settings::DebugImage())
		Renderer::drawRect(mViewport.x, mViewport.y, mViewport.w, mViewport.h, 0xFFFF0090, 0xFFFF0090);
}

void VideoScreenSaver::update(int deltaTime)
{
	GameScreenSaverBase::update(deltaTime); 

	if (mVideo)
	{
		if (Settings::getInstance()->getString("ScreenSaverGameInfo") == "start & end")
		{
			int duration = SUBTITLE_DURATION;
			int end = Settings::getInstance()->getInt("ScreenSaverSwapVideoTimeout") - duration;

			if (mTime >= duration - SUBTITLE_FADE && mTime < duration)
			{
				mFade -= (float)deltaTime / SUBTITLE_FADE;
				if (mFade < 0)
					mFade = 0;
			}
			else if (mTime >= end - SUBTITLE_FADE && mTime < end)
			{
				mFade += (float)deltaTime / SUBTITLE_FADE;
				if (mFade > 1)
					mFade = 1;
			}
			else if (mTime > duration && mTime < end - SUBTITLE_FADE)
				mFade = 0;
		}
	
		mTime += deltaTime;	
		mVideo->update(deltaTime);
	}
}
