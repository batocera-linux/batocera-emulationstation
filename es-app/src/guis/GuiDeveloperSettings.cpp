#include "guis/GuiDeveloperSettings.h"

#include <cmath>
#include <functional>

#include "guis/GuiMenu.h"
#include "guis/GuiMsgBox.h"
#include "guis/GuiLoading.h"
#include "components/OptionListComponent.h"
#include "components/SliderComponent.h"
#include "components/SwitchComponent.h"
#include "renderers/Renderer.h"
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"
#include "views/ViewController.h"
#include "ApiSystem.h"
#include "FileData.h"
#include "Gamelist.h"
#include "InputConfig.h"
#include "LocaleES.h"
#include "Log.h"
#include "Paths.h"
#include "Settings.h"
#include "SystemConf.h"
#include "SystemData.h"
#include "ThreadedHasher.h"
#include "Window.h"
#include "guis/GuiFormatDriveSettings.h"

GuiDeveloperSettings::GuiDeveloperSettings(Window* window)
	: GuiSettings(window, _("FRONTEND DEVELOPER OPTIONS").c_str())
{
	addVideoOptions();
	addTools();
	addDisplaySettings();
	addDataManagement();
	addUserInterfaceOptions();
	addOptimizations();

	onFinalize([this] { applyChanges(); });
}

void GuiDeveloperSettings::addVideoOptions()
{
	addGroup(_("VIDEO OPTIONS"));

	// maximum vram
	auto max_vram = std::make_shared<SliderComponent>(mWindow, 40.f, 1000.f, 10.f, "Mb");
	max_vram->setValue((float)(Settings::getInstance()->getInt("MaxVRAM")));
	addWithLabel(_("VRAM LIMIT"), max_vram);
	addSaveFunc([max_vram] { Settings::getInstance()->setInt("MaxVRAM", (int)round(max_vram->getValue())); });

	addSwitch(_("SHOW FRAMERATE"), _("Also turns on the emulator's native FPS counter, if available."), "DrawFramerate", true, nullptr);
	addSwitch(_("VSYNC"), "VSync", true, [] { Renderer::setSwapInterval(); });

	// Antialiasing (solves flickering issues with AMD on Windows in some cases)
	auto antiAliasing = std::make_shared<OptionListComponent<int>>(mWindow, _("ANTI-ALIASING (MSAA)"), false);
	antiAliasing->add(_("DISABLED"), 0, Settings::getInstance()->getInt("AntiAliasing") == 0);
	antiAliasing->add("2X", 2, Settings::getInstance()->getInt("AntiAliasing") == 2);
	antiAliasing->add("4X", 4, Settings::getInstance()->getInt("AntiAliasing") == 4);
	if (!antiAliasing->hasSelection())
		antiAliasing->selectFirstItem();
	addWithLabel(_("ANTI-ALIASING (MSAA)"), antiAliasing);
	addSaveFunc([this, antiAliasing]
	{
		if (Settings::getInstance()->setInt("AntiAliasing", antiAliasing->getSelected()))
			setVariable("reboot", true);
	});

	auto fpsLimit = std::make_shared<OptionListComponent<int>>(mWindow, _("FPS LIMIT"), false);
	fpsLimit->add(_("NO"), 0, Settings::FpsLimit() == 0);
	for (int fps : { 25, 30, 50, 60, 75, 90, 100, 120, 144 })
		fpsLimit->add(std::to_string(fps), fps, Settings::FpsLimit() == fps);
	addWithLabel(_("FPS LIMIT"), fpsLimit);
	addSaveFunc([fpsLimit] { Settings::setFpsLimit(fpsLimit->getSelected()); });

#ifdef BATOCERA
	// overscan
	auto overscan_enabled = std::make_shared<SwitchComponent>(mWindow);
	overscan_enabled->setState(Settings::getInstance()->getBool("Overscan"));
	addWithLabel(_("OVERSCAN"), overscan_enabled);
	addSaveFunc([overscan_enabled]
	{
		if (Settings::getInstance()->getBool("Overscan") != overscan_enabled->getState())
		{
			Settings::getInstance()->setBool("Overscan", overscan_enabled->getState());
			ApiSystem::getInstance()->setOverscan(overscan_enabled->getState());
		}
	});

	auto gpus = ApiSystem::getInstance()->getGpus();
	if (gpus.size() > 1)
	{
		std::string selectedGpu = SystemConf::getInstance()->get("display.gpu");

		auto optionsGpu = std::make_shared<OptionListComponent<std::string>>(mWindow, _("GRAPHICS CARD"), false);
		optionsGpu->add(_("AUTO"), "", selectedGpu.empty());
		for (auto gpu : gpus)
		{
			auto pos = gpu.find(' ');
			if (pos != std::string::npos)
				optionsGpu->add(gpu.substr(pos + 1), gpu.substr(0, pos), selectedGpu == gpu.substr(0, pos));
		}
		if (!optionsGpu->hasSelection())
			optionsGpu->selectFirstItem();

		addWithDescription(_("GRAPHICS CARD"), _("The card that EmulationStation and games render on. The screen stays on the card it is plugged into."), optionsGpu);
		addSaveFunc([this, optionsGpu]
		{
			if (optionsGpu->changed())
			{
				SystemConf::getInstance()->set("display.gpu", optionsGpu->getSelected());
				setVariable("reboot", true);
			}
		});
	}
#endif

#ifdef _RPI_
	// Video Player - VideoOmxPlayer
	auto omx_player = std::make_shared<SwitchComponent>(mWindow);
	omx_player->setState(Settings::getInstance()->getBool("VideoOmxPlayer"));
	addWithLabel(_("USE OMX PLAYER (HARDWARE ACCELERATED)"), omx_player);
	Window* window = mWindow;
	addSaveFunc([omx_player, window]
	{
		// need to reload all views to re-create the right video components
		bool needReload = Settings::getInstance()->getBool("VideoOmxPlayer") != omx_player->getState();

		Settings::getInstance()->setBool("VideoOmxPlayer", omx_player->getState());

		if (needReload)
		{
			ViewController::get()->reloadAll(window);
			window->closeSplashScreen();
		}
	});
#endif
}

void GuiDeveloperSettings::addTools()
{
	Window* window = mWindow;

	addGroup(_("TOOLS"));

#ifndef WIN32
	// GAME AT STARTUP
	if (!SystemConf::getInstance()->get("global.bootgame.path").empty())
	{
		std::string gamelabel = SystemConf::getInstance()->get("global.bootgame.path");
		gamelabel = Utils::FileSystem::getStem(gamelabel) + " [" + Utils::FileSystem::getStem(Utils::FileSystem::getParent(gamelabel)) + "]";

		addWithDescription(_("STOP LAUNCHING THIS GAME AT STARTUP"), gamelabel, nullptr, [this]
		{
			SystemConf::getInstance()->set("global.bootgame.path", "");
			SystemConf::getInstance()->set("global.bootgame.cmd", "");

			close();
		});
	}
#endif

	// WEB ACCESS
	auto hostName = Utils::String::toLower(ApiSystem::getInstance()->getHostsName());

	auto webAccess = std::make_shared<SwitchComponent>(mWindow);
	webAccess->setState(Settings::getInstance()->getBool("PublicWebAccess"));
	addWithDescription(_("ENABLE PUBLIC WEB API ACCESS"), Utils::String::format(_("Allow public web access API using %s").c_str(), std::string("http://" + hostName + ":1234").c_str()), webAccess);
	addSaveFunc([this, webAccess]
	{
		if (Settings::getInstance()->setBool("PublicWebAccess", webAccess->getState()))
		{
			setVariable("reboot", true);
			setVariable("exitreboot", true);
		}
	});

	// log level
	auto logLevel = std::make_shared<OptionListComponent<std::string>>(mWindow, _("LOG LEVEL"), false);

	auto level = Settings::getInstance()->getString("LogLevel");
	if (level.empty())
		level = "default";

	for (const std::string mode : { "default", "disabled", "warning", "error", "debug" })
		logLevel->add(_(mode.c_str()), mode, level == mode);

	addWithLabel(_("LOG LEVEL"), logLevel);
	addSaveFunc([logLevel]
	{
		if (Settings::getInstance()->setString("LogLevel", logLevel->getSelected() == "default" ? "" : logLevel->getSelected()))
			Log::init();
	});

	if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::SUPPORTFILE))
	{
		// support
		addEntry(_("CREATE A SUPPORT FILE"), true, [window]
		{
#if WIN32
			std::string question = _("CREATE A SUPPORT FILE? IT INCLUDES LOGS, CONFIGURATION FILES AND SYSTEM INFORMATION (PASSWORDS ARE MASKED).");
#else
			std::string question = _("CREATE A SUPPORT FILE? THIS INCLUDES ALL DATA IN YOUR SYSTEM FOLDER.");
#endif
			window->pushGui(new GuiMsgBox(window, question, _("YES"),
			[window]
			{
				window->pushGui(new GuiLoading<bool>(window, _("PLEASE WAIT"),
					[](auto gui) { return ApiSystem::getInstance()->generateSupportFile(); },
					[window](bool created)
					{
						window->pushGui(new GuiMsgBox(window, created ? _("SUPPORT FILE CREATED IN SAVES FOLDER") : _("SUPPORT FILE CREATION FAILED"), _("OK")));
					}));
			},
			_("NO"), nullptr));
		});
	}

	if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::DISKFORMAT))
		addEntry(_("FORMAT A DISK"), true, [this] { openFormatDriveSettings(); });

	addWithDescription(_("CLEAN GAMELISTS & REMOVE UNUSED MEDIA"), _("Remove unused entries, and clean references to missing medias."), nullptr, [window]
	{
		window->pushGui(new GuiMsgBox(window, _("ARE YOU SURE?"), _("YES"), [window]
		{
			int idx = 0;
			for (auto system : SystemData::sSystemVector)
			{
				window->renderSplashScreen(_("Cleaning") + ": " + system->getFullName(), (float)idx / (float)SystemData::sSystemVector.size());
				cleanupGamelist(system);
				idx++;
			}

			window->closeSplashScreen();
		}, _("NO"), nullptr));
	});

	addWithDescription(_("RESET GAMELISTS USAGE DATA"), _("Reset values of GameTime, PlayCount and LastPlayed metadata."), nullptr, [window]
	{
		window->pushGui(new GuiMsgBox(window, _("ARE YOU SURE?"), _("YES"), [window]
		{
			int idx = 0;
			for (auto system : SystemData::sSystemVector)
			{
				window->renderSplashScreen(_("Cleaning") + ": " + system->getFullName(), (float)idx / (float)SystemData::sSystemVector.size());
				resetGamelistUsageData(system);
				idx++;
			}

			window->closeSplashScreen();

			ViewController::reloadAllGames(window, false);
		}, _("NO"), nullptr));
	});

	addWithDescription(_("RESET FILE EXTENSIONS"), _("Reset customized file extensions filters to default."), nullptr, [window]
	{
		for (auto system : SystemData::sSystemVector)
			Settings::getInstance()->setString(system->getName() + ".HiddenExt", "");

		Settings::getInstance()->saveFile();
		ViewController::reloadAllGames(window, false);
	});

	addEntry(_("REDETECT ALL GAMES' LANG/REGION"), false, [window]
	{
		window->pushGui(new GuiLoading<int>(window, _("PLEASE WAIT"), [](auto gui)
		{
			for (auto system : SystemData::sSystemVector)
			{
				if (system->isCollection() || !system->isGameSystem())
					continue;

				for (auto game : system->getRootFolder()->getFilesRecursive(GAME))
					game->detectLanguageAndRegion(true);
			}

			return 0;
		}));
	});

	addEntry(_("FIND ALL GAMES WITH NETPLAY/ACHIEVEMENTS"), false, [window] { ThreadedHasher::start(window, ThreadedHasher::HASH_ALL, true); });

	addEntry(_("CLEAR CACHES"), true, [window]
	{
		auto rootPath = Utils::FileSystem::getGenericPath(Paths::getUserEmulationStationPath());

		Utils::FileSystem::deleteDirectoryFiles(rootPath + "/tmp/");
		Utils::FileSystem::deleteDirectoryFiles(Utils::FileSystem::getTempPath());
		Utils::FileSystem::deleteDirectoryFiles(Utils::FileSystem::getPdfTempPath());

		ViewController::reloadAllGames(window, false);
	});
}

void GuiDeveloperSettings::addDisplaySettings()
{
	addGroup(_("DISPLAY SETTINGS"));

	// Liste de choix liée à un réglage texte, dont le changement demande un redémarrage
	auto addRebootOption = [this](const std::string& title, const std::string& label, const std::string& key,
		const std::vector<std::pair<std::string, std::string>>& values)
	{
		auto list = std::make_shared<OptionListComponent<std::string>>(mWindow, title, false);
		list->addRange(values, Settings::getInstance()->getString(key));

		addWithLabel(label, list);
		addSaveFunc([this, list, key]
		{
			if (Settings::getInstance()->setString(key, list->getSelected()))
				setVariable("reboot", true);
		});
	};

	const std::vector<std::pair<std::string, std::string>> scales = { { _("AUTO"), "" },{ "100%", "1.0" },{ "110%", "1.1" },{ "125%", "1.25" },{ "133%", "1.31" },{ "150%", "1.5" },{ "175%", "1.75" },{ "200%", "2" },{ "75%", "0.75" },{ "50%", "0.5" } };
	const std::vector<std::pair<std::string, std::string>> yesNo = { { _("AUTO"), "" },{ "YES", "true" },{ "NO", "false" } };

	addRebootOption(_("MENU FONT SCALE"), _("MENU FONT SCALE"), "MenuFontScale", scales);
	addRebootOption(_("FONT SCALE"), _("THEME FONT SCALE"), "FontScale", scales);
	addRebootOption(_("FULL SCREEN MENUS"), _("FULL SCREEN MENUS"), "FullScreenMenu", yesNo);
	addRebootOption(_("FORCE SMALL SCREEN THEMING"), _("FORCE SMALL SCREEN THEMING"), "ForceSmallScreen", yesNo);
}

void GuiDeveloperSettings::addDataManagement()
{
	addGroup(_("DATA MANAGEMENT"));

	// ExcludeMultiDiskContent
	auto excludeMultiDiskContent = std::make_shared<SwitchComponent>(mWindow);
	excludeMultiDiskContent->setState(Settings::getInstance()->getBool("RemoveMultiDiskContent"));
	addWithLabel(_("IGNORE MULTI-FILE DISK CONTENT (CUE/GDI/CCD/M3U)"), excludeMultiDiskContent);
	addSaveFunc([excludeMultiDiskContent] { Settings::getInstance()->setBool("RemoveMultiDiskContent", excludeMultiDiskContent->getState()); });

	// enable filters (ForceDisableFilters)
	auto enable_filter = std::make_shared<SwitchComponent>(mWindow);
	enable_filter->setState(!Settings::getInstance()->getBool("ForceDisableFilters"));
	addWithDescription(_("ENABLE GAME FILTERING"), _("Whether to show or hide game filtering related settings in the view options."), enable_filter);
	addSaveFunc([enable_filter] { Settings::getInstance()->setBool("ForceDisableFilters", !enable_filter->getState()); });

	// gamelist saving
	auto save_gamelists = std::make_shared<SwitchComponent>(mWindow);
	save_gamelists->setState(Settings::getInstance()->getBool("SaveGamelistsOnExit"));
	addWithLabel(_("SAVE METADATA ON EXIT"), save_gamelists);
	addSaveFunc([save_gamelists] { Settings::getInstance()->setBool("SaveGamelistsOnExit", save_gamelists->getState()); });

	// gamelist
	auto parse_gamelists = std::make_shared<SwitchComponent>(mWindow);
	parse_gamelists->setState(Settings::getInstance()->getBool("ParseGamelistOnly"));
	addWithDescription(_("PARSE GAMELISTS ONLY"), _("Debug tool: Don't check if the ROMs actually exist. Can cause problems!"), parse_gamelists);
	addSaveFunc([parse_gamelists] { Settings::getInstance()->setBool("ParseGamelistOnly", parse_gamelists->getState()); });

	// Local Art
	auto local_art = std::make_shared<SwitchComponent>(mWindow);
	local_art->setState(Settings::getInstance()->getBool("LocalArt"));
	addWithDescription(_("SEARCH FOR LOCAL ART"), _("If no image is specified in the gamelist, try to find media with the same filename to use."), local_art);
	addSaveFunc([local_art] { Settings::getInstance()->setBool("LocalArt", local_art->getState()); });
}

void GuiDeveloperSettings::addUserInterfaceOptions()
{
	addGroup(_("USER INTERFACE"));

	// carousel transition option
	auto move_carousel = std::make_shared<SwitchComponent>(mWindow);
	move_carousel->setState(Settings::getInstance()->getBool("MoveCarousel"));
	addWithLabel(_("CAROUSEL TRANSITIONS"), move_carousel);
	addSaveFunc([move_carousel] { Settings::getInstance()->setBool("MoveCarousel", move_carousel->getState()); });

	// quick system select (left/right in game list view)
	auto quick_sys_select = std::make_shared<SwitchComponent>(mWindow);
	quick_sys_select->setState(Settings::getInstance()->getBool("QuickSystemSelect"));
	addWithLabel(_("QUICK SYSTEM SELECT"), quick_sys_select);
	addSaveFunc([quick_sys_select] { Settings::getInstance()->setBool("QuickSystemSelect", quick_sys_select->getState()); });

	// quick jump next letter (R2/L2 in game list view)
	auto quick_jump_letter = std::make_shared<SwitchComponent>(mWindow);
	quick_jump_letter->setState(Settings::getInstance()->getBool("QuickJumpLetter"));
	addWithLabel(_("QUICK JUMP LETTER"), quick_jump_letter);
	addSaveFunc([quick_jump_letter] { Settings::getInstance()->setBool("QuickJumpLetter", quick_jump_letter->getState()); });

	// Enable OSK (On-Screen-Keyboard)
	auto osk_enable = std::make_shared<SwitchComponent>(mWindow);
	osk_enable->setState(Settings::getInstance()->getBool("UseOSK"));
	addWithLabel(_("ON-SCREEN KEYBOARD"), osk_enable);
	addSaveFunc([osk_enable] { Settings::getInstance()->setBool("UseOSK", osk_enable->getState()); });

#if defined(_WIN32) || defined(X86) || defined(X86_64)
	// Hide EmulationStation Window when running a game ( windows only )
	auto hideWindowScreen = std::make_shared<SwitchComponent>(mWindow);
	hideWindowScreen->setState(Settings::getInstance()->getBool("HideWindow"));
	addWithLabel(_("HIDE EMULATIONSTATION WHEN RUNNING A GAME"), hideWindowScreen);
	addSaveFunc([hideWindowScreen] { Settings::getInstance()->setBool("HideWindow", hideWindowScreen->getState()); });
#endif

#if defined(WIN32) && !defined(_DEBUG)
	// full exit
	auto fullExitMenu = std::make_shared<SwitchComponent>(mWindow);
	fullExitMenu->setState(!Settings::getInstance()->getBool("ShowOnlyExit"));
	addWithLabel(_("COMPLETE QUIT MENU"), fullExitMenu);
	addSaveFunc([fullExitMenu] { Settings::getInstance()->setBool("ShowOnlyExit", !fullExitMenu->getState()); });
#endif

	if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::GAMESETTINGS))
	{
		auto retroarchRgui = std::make_shared<OptionListComponent<std::string>>(mWindow, _("RETROARCH MENU DRIVER"), false);
		retroarchRgui->addRange({ { _("AUTO"), "" },{ "rgui", "rgui" },{ "xmb", "xmb" },{ "ozone", "ozone" },{ "glui", "glui" } }, SystemConf::getInstance()->get("global.retroarch.menu_driver"));
		addWithLabel(_("RETROARCH MENU DRIVER"), retroarchRgui);
		addSaveFunc([retroarchRgui] { SystemConf::getInstance()->set("global.retroarch.menu_driver", retroarchRgui->getSelected()); });
	}

	auto invertJoy = std::make_shared<SwitchComponent>(mWindow);
	invertJoy->setState(Settings::getInstance()->getBool("InvertButtons"));
	addWithDescription(_("SWITCH CONFIRM & CANCEL BUTTONS IN EMULATIONSTATION"), _("Switches the South and East buttons' functionality"), invertJoy);
	addSaveFunc([this, invertJoy]
	{
		if (Settings::getInstance()->setBool("InvertButtons", invertJoy->getState()))
		{
			InputConfig::AssignActionButtons();
			setVariable("reloadAll", true);
		}
	});

	auto invertLongPress = std::make_shared<SwitchComponent>(mWindow);
	invertLongPress->setState(Settings::getInstance()->getBool("GameOptionsAtNorth"));
	addWithDescription(_("ACCESS GAME OPTIONS WITH NORTH BUTTON"), _("Switches to short-press North for Savestates & long-press South button for Game Options"), invertLongPress);
	addSaveFunc([this, invertLongPress]
	{
		if (Settings::getInstance()->setBool("GameOptionsAtNorth", invertLongPress->getState()))
			setVariable("reloadAll", true);
	});

	auto deleteShortcut = std::make_shared<OptionListComponent<std::string>>(mWindow, _("DELETE GAME SHORTCUT"), false);
	std::string currentDeleteShortcut = Settings::getInstance()->getString("DeleteGameShortcut");
	if (currentDeleteShortcut != "delete" && currentDeleteShortcut != "hotkey+back")
		currentDeleteShortcut = "none";

	deleteShortcut->add(_("NONE"), "none", currentDeleteShortcut == "none");
	deleteShortcut->add(_("DELETE KEY (KEYBOARD)"), "delete", currentDeleteShortcut == "delete");
	deleteShortcut->add("HOTKEY + BACK", "hotkey+back", currentDeleteShortcut == "hotkey+back");

	addWithDescription(_("DELETE GAME SHORTCUT"), _("Opens the delete game confirmation dialog directly from the gamelist"), deleteShortcut);
	addSaveFunc([deleteShortcut]
	{
		Settings::getInstance()->setString("DeleteGameShortcut", deleteShortcut->getSelected());
	});

	auto firstJoystickOnly = std::make_shared<SwitchComponent>(mWindow);
	firstJoystickOnly->setState(Settings::getInstance()->getBool("FirstJoystickOnly"));
	addWithLabel(_("CONTROL EMULATIONSTATION WITH FIRST JOYSTICK ONLY"), firstJoystickOnly);
	addSaveFunc([firstJoystickOnly] { Settings::getInstance()->setBool("FirstJoystickOnly", firstJoystickOnly->getState()); });

	// Keep default behavior, but make it configurable
	addSwitch(_("RIGHT ANALOG STICK CHANGES VOLUME"),
		_("Move the right stick up/down to raise or lower the audio volume."),
		"RightStickVolume", true, nullptr);

	auto gun_mt = std::make_shared<SliderComponent>(mWindow, 0.f, 10.f, 0.1f, "%");
	gun_mt->setValue(Settings::getInstance()->getFloat("GunMoveTolerence"));
	addWithLabel(_("GUN MOVE TOLERENCE"), gun_mt);
	addSaveFunc([gun_mt] { Settings::getInstance()->setFloat("GunMoveTolerence", gun_mt->getValue()); });

#if defined(BATOCERA)
	// PS3 controller enable
	auto enable_ps3 = std::make_shared<SwitchComponent>(mWindow);
	enable_ps3->setState(SystemConf::getInstance()->getBool("controllers.ps3.enabled"));
	addWithDescription(_("ENABLE PS3 CONTROLLER SUPPORT"), _("Might have negative impact on security."), enable_ps3);
	addSaveFunc([enable_ps3]
	{
		bool ps3Enabled = enable_ps3->getState();
		if (ps3Enabled != SystemConf::getInstance()->getBool("controllers.ps3.enabled"))
		{
			SystemConf::getInstance()->setBool("controllers.ps3.enabled", ps3Enabled);
			SystemConf::getInstance()->saveSystemConf();
			if (SystemConf::getInstance()->getBool("controllers.bluetooth.enabled"))
				ApiSystem::getInstance()->enableBluetooth();
		}
	});
#endif

#if defined(WIN32)
	auto hidJoysticks = std::make_shared<SwitchComponent>(mWindow);
	hidJoysticks->setState(Settings::getInstance()->getBool("HidJoysticks"));
	addWithLabel(_("ENABLE HID JOYSTICK DRIVERS"), hidJoysticks);
	addSaveFunc([hidJoysticks] { Settings::getInstance()->setBool("HidJoysticks", hidJoysticks->getState()); });

	// Network Indicator
	auto networkIndicator = std::make_shared<SwitchComponent>(mWindow);
	networkIndicator->setState(Settings::getInstance()->getBool("ShowNetworkIndicator"));
	addWithLabel(_("SHOW NETWORK INDICATOR"), networkIndicator);
	addSaveFunc([networkIndicator] { Settings::getInstance()->setBool("ShowNetworkIndicator", networkIndicator->getState()); });
#endif
}

void GuiDeveloperSettings::addOptimizations()
{
	addGroup(_("OPTIMIZATIONS"));

	// preload UI
	auto preloadUI = std::make_shared<SwitchComponent>(mWindow);
	preloadUI->setState(Settings::getInstance()->getBool("PreloadUI"));
	addWithDescription(_("PRELOAD UI ELEMENTS ON BOOT"), _("Reduces lag when entering gamelists from the system menu, increases boot time"), preloadUI);
	addSaveFunc([preloadUI] { Settings::getInstance()->setBool("PreloadUI", preloadUI->getState()); });

	// preload Medias
	auto preloadMedias = std::make_shared<SwitchComponent>(mWindow);
	preloadMedias->setState(Settings::getInstance()->getBool("PreloadMedias"));
	addWithDescription(_("PRELOAD METADATA MEDIA ON BOOT"), _("Reduces lag when scrolling through a fully scraped gamelist, increases boot time"), preloadMedias);
	addSaveFunc([preloadMedias] { Settings::getInstance()->setBool("PreloadMedias", preloadMedias->getState()); });

	// directory depth to index
	int curDepth = Settings::IndexDirectoryDepth();
	auto dirDepth = std::make_shared<OptionListComponent<int>>(mWindow, _("DIRECTORY DEPTH TO INDEX"), false);
	dirDepth->add(_("UNLIMITED"), 0, curDepth <= 0);
	for (int i = 1; i <= 10; i++)
		dirDepth->add(std::to_string(i), i, curDepth == i);
	if (curDepth > 10)
		dirDepth->add(std::to_string(curDepth), curDepth, true);
	addWithDescription(_("DIRECTORY DEPTH TO INDEX"), _("Maximum depth scanned inside each ROM folder, to ignore subfolders with many files."), dirDepth);
	addSaveFunc([this, dirDepth]
	{
		if (Settings::setIndexDirectoryDepth(dirDepth->getSelected()))
			setVariable("reloadGames", true);
	});

	// threaded loading
	auto threadedLoading = std::make_shared<SwitchComponent>(mWindow);
	threadedLoading->setState(Settings::getInstance()->getBool("ThreadedLoading"));
	addWithLabel(_("THREADED LOADING"), threadedLoading);
	addSaveFunc([threadedLoading] { Settings::getInstance()->setBool("ThreadedLoading", threadedLoading->getState()); });

	// async image loading
	auto asyncImages = std::make_shared<SwitchComponent>(mWindow);
	asyncImages->setState(Settings::getInstance()->getBool("AsyncImages"));
	addWithLabel(_("ASYNC IMAGE LOADING"), asyncImages);
	addSaveFunc([asyncImages] { Settings::getInstance()->setBool("AsyncImages", asyncImages->getState()); });

	// optimizeVram
	auto optimizeVram = std::make_shared<SwitchComponent>(mWindow);
	optimizeVram->setState(Settings::getInstance()->getBool("OptimizeVRAM"));
	addWithLabel(_("OPTIMIZE IMAGES VRAM USE"), optimizeVram);
	addSaveFunc([optimizeVram] { Settings::getInstance()->setBool("OptimizeVRAM", optimizeVram->getState()); });

	// optimizeVideo
	auto optimizeVideo = std::make_shared<SwitchComponent>(mWindow);
	optimizeVideo->setState(Settings::getInstance()->getBool("OptimizeVideo"));
	addWithLabel(_("OPTIMIZE VIDEO VRAM USAGE"), optimizeVideo);
	addSaveFunc([optimizeVideo] { Settings::getInstance()->setBool("OptimizeVideo", optimizeVideo->getState()); });

	addSwitch(_("USE FILESYSTEM CACHE"), "UseFileCache", true, [] { Utils::FileSystem::FileSystemCache::reset(); });
}

void GuiDeveloperSettings::applyChanges()
{
	Window* window = mWindow;

	if (getVariable("reboot"))
		window->displayNotificationMessage(_U("\uF011  ") + _("REBOOT REQUIRED TO APPLY THE NEW CONFIGURATION"));

	if (getVariable("reloadGames"))
		ViewController::reloadAllGames(window, false);
	else if (getVariable("reloadAll"))
	{
		ViewController::get()->reloadAll(window);
		window->closeSplashScreen();
	}
}

void GuiDeveloperSettings::openFormatDriveSettings()
{
	mWindow->pushGui(new GuiFormatDriveSettings(mWindow));
}
