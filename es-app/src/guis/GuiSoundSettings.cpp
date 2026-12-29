#include "GuiSoundSettings.h"
#include "SystemConf.h"
#include "components/SwitchComponent.h"
#include "ThemeData.h"
#include "ApiSystem.h"
#include "views/UIModeController.h"
#include "components/OptionListComponent.h"
#include "guis/GuiMsgBox.h"
#include "views/ViewController.h"
#include "Scripting.h"
#include "ThreadedHasher.h"
#include "scrapers/ThreadedScraper.h"
#include "utils/Platform.h"
#include "GuiMenu.h"
#include "VolumeControl.h"
#include "components/SliderComponent.h"
#include "AudioManager.h"
#include "FavoriteMusicManager.h"
#include "GuiFavoriteMusicSelector.h"
#include "streaming/MusicService.h"
#include "GuiMusicServicePairing.h"

GuiSoundSettings::GuiSoundSettings(Window* window, int selectDefault) : GuiSettings(window, _("SOUND SETTINGS").c_str())
{
	auto s = this;

	if (VolumeControl::getInstance()->isAvailable())
	{
		addGroup(_("VOLUME"));

		// volume
		auto volume = std::make_shared<SliderComponent>(mWindow, 0.f, 100.f, 1.f, "%");
		volume->setValue((float)VolumeControl::getInstance()->getVolume());
		volume->setOnValueChanged([](const float& newVal) { VolumeControl::getInstance()->setVolume((int)Math::round(newVal)); });
		addWithLabel(_("SYSTEM VOLUME"), volume);
		addSaveFunc([this, volume]
			{
				VolumeControl::getInstance()->setVolume((int)Math::round(volume->getValue()));
#if !WIN32
				SystemConf::getInstance()->set("audio.volume", std::to_string((int)round(volume->getValue())));
#endif
			});

		// Video Volume
		if (Settings::getInstance()->getBool("VideoAudio"))
		{
			auto videoVolume = std::make_shared<SliderComponent>(mWindow, 0.f, 100.f, 1.f, "%");
			videoVolume->setValue(Settings::getInstance()->getInt("VideoVolume"));
			videoVolume->setOnValueChanged([](const float& newVal) { Settings::getInstance()->setInt("VideoVolume", (int)round(newVal)); });
			addWithLabel(_("VIDEO VOLUME"), videoVolume);
		}

		if (Settings::getInstance()->getBool("audio.bgmusic"))
		{
			// Music Volume
			auto musicVolume = std::make_shared<SliderComponent>(mWindow, 0.f, 100.f, 1.f, "%");
			musicVolume->setValue(Settings::getInstance()->getInt("MusicVolume"));
			musicVolume->setOnValueChanged([](const float& newVal) { Settings::getInstance()->setInt("MusicVolume", (int)round(newVal)); });
			addWithLabel(_("MUSIC VOLUME"), musicVolume);
		}

		addSwitch(_("SHOW OVERLAY WHEN VOLUME CHANGES"), "VolumePopup", true);
	}

	addGroup(_("SOUNDS"));

	addSwitch(_("ENABLE NAVIGATION SOUNDS"), "EnableSounds", true, []
		{
			if (Settings::getInstance()->getBool("EnableSounds") && PowerSaver::getMode() == PowerSaver::INSTANT)
			{
				Settings::getInstance()->setPowerSaverMode("default");
				PowerSaver::init();
			}
		});

	auto videoSwitch = addSwitch(_("ENABLE VIDEO PREVIEW AUDIO"), "VideoAudio", true, nullptr, selectDefault == 1);
	videoSwitch->setOnChangedCallback([this, s, videoSwitch]
		{
			Settings::getInstance()->setBool("VideoAudio", videoSwitch->getState());
					
			Window* w = mWindow;
			delete s;			
			w->pushGui(new GuiSoundSettings(w, 1));
		});

	addGroup(_("MUSIC"));

	auto musicSwitch = addSwitch(_("FRONTEND MUSIC"), "audio.bgmusic", true, []
		{
			if (Settings::getInstance()->getBool("audio.bgmusic"))
				AudioManager::getInstance()->playRandomMusic();
			else
				AudioManager::getInstance()->stopMusic();
		}, selectDefault == 2);

	musicSwitch->setOnChangedCallback([this, s, musicSwitch]
		{
			Settings::getInstance()->setBool("audio.bgmusic", musicSwitch->getState());

			Window* w = mWindow;
			delete s;
			w->pushGui(new GuiSoundSettings(w, 2));
		});

	if (Settings::getInstance()->getBool("audio.bgmusic"))
	{
		auto musicServices = MusicService::getAvailable();
		if (!musicServices.empty())
		{
			Window* window = mWindow;

			std::vector<std::pair<std::string, std::string>> sources = { { _("LOCAL FILES"), "" } };
			for (auto service : musicServices)
				sources.push_back(std::make_pair(service->getName(), service->getId()));

			// Applied as soon as it changes, not when the menu closes
			auto source = addOptionList(_("MUSIC SOURCE"), sources, "audio.source", true, nullptr);
			source->setSelectedChangedCallback([window](const std::string& id)
				{
					if (Settings::getInstance()->getString("audio.source") == id)
						return;

					Settings::getInstance()->setString("audio.source", id);
					Settings::getInstance()->saveFile();
					AudioManager::getInstance()->changeSource();

					auto selected = MusicService::getSelected();
					if (selected != nullptr && selected->getLoginType() == MusicService::LoginType::CODE && !selected->isLinked())
						window->pushGui(new GuiMusicServicePairing(window, selected, nullptr));
				});

			for (auto service : musicServices)
				addEntry(Utils::String::toUpper(service->getName()), true, [window, service] { openMusicServiceSettings(window, service); });
		}

		addSwitch(_("DISPLAY SONG TITLES"), "audio.display_titles", true);

		// how long to display the song titles?
		auto titles_time = std::make_shared<SliderComponent>(mWindow, 2.f, 120.f, 2.f, "s");
		titles_time->setValue(Settings::getInstance()->getInt("audio.display_titles_time"));
		addWithLabel(_("SONG TITLE DISPLAY DURATION"), titles_time);
		addSaveFunc([titles_time] {
			Settings::getInstance()->setInt("audio.display_titles_time", (int)Math::round(titles_time->getValue()));
			});

		addSwitch(_("ONLY PLAY SYSTEM-SPECIFIC MUSIC FOLDER"), "audio.persystem", true, [] { AudioManager::getInstance()->changePlaylist(ViewController::get()->getState().getSystem()->getTheme(), true); });
		addSwitch(_("PLAY SYSTEM-SPECIFIC MUSIC"), "audio.thememusics", true, [] { AudioManager::getInstance()->changePlaylist(ViewController::get()->getState().getSystem()->getTheme(), true); });
		addSwitch(_("LOWER MUSIC WHEN PLAYING VIDEO"), "VideoLowersMusic", true);


		auto favoriteSwitch = std::make_shared<SwitchComponent>(mWindow);
		std::string favoritesFile = FavoriteMusicManager::getFavoriteMusicFilePath();
		bool hasFavorites = false;
		if (Utils::FileSystem::exists(favoritesFile))
		{
			auto favorites = FavoriteMusicManager::loadFavoriteSongs(favoritesFile);
			hasFavorites = !favorites.empty();
		}
		bool shouldUseFavorites = Settings::getInstance()->getBool("audio.useFavoriteMusic") && hasFavorites;
		if (Settings::getInstance()->getBool("audio.useFavoriteMusic") && !hasFavorites)
		{
			Settings::getInstance()->setBool("audio.useFavoriteMusic", false);
			Settings::getInstance()->saveFile();
		}
		favoriteSwitch->setState(shouldUseFavorites);
		addWithDescription(_("PLAY ONLY SONGS FROM YOUR FAVORITES PLAYLIST"), "", favoriteSwitch, nullptr);
		addSaveFunc([favoriteSwitch, hasFavorites]()
			{
				bool useFavorite = favoriteSwitch->getState();
				if (useFavorite && !hasFavorites)
				{
					useFavorite = false;
				}
				Settings::getInstance()->setBool("audio.useFavoriteMusic", useFavorite);
				Settings::getInstance()->saveFile();
				AudioManager::getInstance()->playRandomMusic(useFavorite);
			});

		addEntry(_("SELECTION OF FAVORITE SONGS"), true, [this] {
			GuiFavoriteMusicSelector::openSelectFavoriteSongs(mWindow, false, true);
			});
	}
}

void GuiSoundSettings::openMusicServiceSettings(Window* window, MusicService* service)
{
	service->refresh();

	// Nothing to link : the playlists come from the service, start it if it isn't the music source
	bool needsAccount = service->getLoginType() != MusicService::LoginType::NONE;
	if (!needsAccount && !service->isLinked())
		service->startService();

	auto s = new GuiSettings(window, Utils::String::toUpper(service->getName()));
	if (needsAccount)
		s->addGroup(_("ACCOUNT"));

	if (!service->isLinked())
	{
		if (service->getLoginType() == MusicService::LoginType::CODE)
		{
			s->addEntry(_("LINK ACCOUNT"), true, [window, s, service]
				{
					window->pushGui(new GuiMusicServicePairing(window, service, [window, s, service](bool linked)
						{
							if (!linked)
								return;

							delete s;
							openMusicServiceSettings(window, service);
						}));
				});
		}
		else
			s->addWithDescription(_("THE SERVICE DID NOT ANSWER"), "", nullptr, nullptr);

		window->pushGui(s);
		return;
	}

	if (needsAccount)
	{
		s->addWithDescription(_("LINKED AS"), service->getAccount(), nullptr, nullptr);
		s->addEntry(_("UNLINK ACCOUNT"), false, [window, s, service]
			{
				window->pushGui(new GuiMsgBox(window, _("UNLINK THIS ACCOUNT?"), _("YES"), [window, s, service]
					{
						bool active = MusicService::getSelected() == service;
						if (active)
							AudioManager::getInstance()->stopMusic(false);

						service->logout();

						if (active)
							AudioManager::getInstance()->playRandomMusic();

						delete s;
						openMusicServiceSettings(window, service);
					}, _("NO"), nullptr));
			});
	}

	s->addGroup(_("PLAYBACK"));

	std::string playlistSetting = "audio." + service->getId() + ".playlist";

	std::vector<std::pair<std::string, std::string>> playlists = { { _("NONE"), "" } };
	for (auto playlist : service->getPlaylists())
		playlists.push_back(std::make_pair(playlist.name, playlist.id));

	auto playlist = s->addOptionList(_("PLAYLIST"), playlists, playlistSetting, true, nullptr);
	playlist->setSelectedChangedCallback([service, playlistSetting](const std::string& id)
		{
			if (Settings::getInstance()->getString(playlistSetting) == id)
				return;

			Settings::getInstance()->setString(playlistSetting, id);
			Settings::getInstance()->saveFile();
			if (MusicService::getSelected() == service && Settings::BackgroundMusic())
				service->play(id);
		});

	if (MusicService::getSelected() == service && AudioManager::getInstance()->isStreaming())
		s->addEntry(_("NEXT TRACK"), false, [service] { service->next(); });

	window->pushGui(s);
}
