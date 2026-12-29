#include "guis/GuiSystemSettings.h"

// Chemins à vérifier avec ceux de GuiMenu.cpp
#include "guis/GuiMenu.h"
#include "guis/GuiMsgBox.h"
#include "guis/GuiBackupStart.h"
#include "guis/GuiInstallStart.h"
#include "guis/GuiRommSettings.h"
#include "guis/GuiDeveloperSettings.h"
#include "guis/GuiRetroAchievementsSettings.h"
#include "guis/GuiNetPlaySettings.h"
#include "guis/GuiBios.h"
#include "guis/GuiSystemInformation.h"
#include "guis/GuiUnmountDriveSettings.h"
#include "guis/GuiDmdSettings.h"
#include "guis/GuiMultiScreensSettings.h"

#include "components/OptionListComponent.h"
#include "components/SliderComponent.h"
#include "components/SwitchComponent.h"
#include "components/TextComponent.h"
#include "math/Misc.h"
#include "resources/Font.h"
#include "utils/FileSystemUtil.h"
#include "utils/Platform.h"
#include "utils/StringUtil.h"
#include "views/UIModeController.h"
#include "ApiSystem.h"
#include "FileSorts.h"
#include "LocaleES.h"
#include "Log.h"
#include "MetaData.h"
#include "PowerSaver.h"

#include "Settings.h"
#include "SystemConf.h"
#include "SystemData.h"
#include "TextToSpeech.h"
#include "ThemeData.h"
#include "Window.h"

GuiSystemSettings::GuiSystemSettings(Window* window, GuiMenu* parentMenu)
	: GuiSettings(window, _("SYSTEM SETTINGS").c_str()), mParentMenu(parentMenu)
{
	addSystemOptions();
	addHardwareOptions();
	addStorageOptions();
	addAdvancedOptions();

	onFinalize([this] { applyChanges(); });
}

void GuiSystemSettings::addSystemOptions()
{
	addGroup(_("SYSTEM"));

	// System informations
	addEntry(_("INFORMATION"), true, [this] { openSystemInformations(); });

	addLanguageOption();
	addKeyboardOptions();
	addTimezoneOption();

	// Clock time format (14:42 or 2:42 pm)
	addSwitch(_("SHOW CLOCK IN 12-HOUR FORMAT"), "ClockMode12", true);

	addPowerAndAccessibilityOptions();
	addUIModeOption();
	addIntegrationOptions();
}

void GuiSystemSettings::addLanguageOption()
{
	auto languageChoice = std::make_shared<OptionListComponent<std::string>>(mWindow, _("LANGUAGE"), false);

	std::string language = SystemConf::getInstance()->get("system.language");
	if (language.empty())
		language = "en_US";

	struct Language
	{
		std::string label;
		std::string code;
		std::string alias;
	};

	const std::vector<Language> languages =
	{
		// force rtl processing
		{ EsLocale::isRTL() ? std::string("العربية") : Font::processRTLText("العربية"), "ar_YE" },
		{ "CATALÀ", "ca_ES" },
		{ "ČEŠTINA", "cs_CZ" },
		{ "CYMRAEG", "cy_GB" },
		{ "DEUTSCH", "de_DE" },
		{ "ΕΛΛΗΝΙΚΆ", "el_GR" },
		{ "ENGLISH (US)", "en_US", "en" },
		{ "ENGLISH (UK)", "en_GB" },
		{ "ESPAÑOL", "es_ES", "es" },
		{ "ESPAÑOL MEXICANO", "es_MX" },
		{ "EUSKARA", "eu_ES" },
		{ "SUOMI", "fi_FI" },
		{ "FRANÇAIS", "fr_FR", "fr" },
		{ "GALEGO", "gl_ES" },
		{ Font::processRTLText("עברית"), "he_IL" },
		{ "HRVATSKI", "hu_HU" },
		{ "BAHASA INDONESIA", "id_ID" },
		{ "ITALIANO", "it_IT" },
		{ "日本語", "ja_JP" },
		{ "한국어", "ko_KR", "ko" },
		{ "NORSK BOKMÅL", "nb_NO" },
		{ "NEDERLANDS", "nl_NL" },
		{ "NORSK NYNORSK", "nn_NO" },
		{ "OCCITAN", "oc_FR" },
		{ "POLSKI", "pl_PL" },
		{ "PORTUGUÊS BRASILEIRO", "pt_BR" },
		{ "PORTUGUÊS", "pt_PT" },
		{ "ROMÂNĂ", "ro_RO" },
		{ "РУССКИЙ", "ru_RU" },
		{ "SLOVENČINA", "sk_SK" },
		{ "SVENSKA", "sv_SE" },
		{ "TÜRKÇE", "tr_TR" },
		{ "УКРАЇНСЬКА", "uk_UA" },
		{ "TIẾNG VIỆT", "vi_VN" },
		{ "简体中文", "zh_CN" },
		{ "正體中文", "zh_TW" }
	};

	for (const auto& l : languages)
		languageChoice->add(l.label, l.code, language == l.code || (!l.alias.empty() && language == l.alias));

	addWithLabel(_("LANGUAGE (REGION)"), languageChoice);
	addSaveFunc([this, languageChoice]
	{
		if (languageChoice->changed() && SystemConf::getInstance()->set("system.language", languageChoice->getSelected()))
		{
			FileSorts::reset();
			MetaDataList::initMetadata();

#ifdef HAVE_INTL
			setVariable("exitreboot", true);
#endif
			setVariable("reloadGuiMenu", true);
		}
	});
}

// Keyboard helper function that parses output "code Description" into a pair { "code", "Description" }
#if !WIN32
static std::vector<std::pair<std::string, std::string>> getScriptOutput(const std::string& command)
{
	std::vector<std::pair<std::string, std::string>> results;
	std::array<char, 128> buffer;
	std::string result;
	std::unique_ptr<FILE, decltype(&pclose)> pipe(popen(command.c_str(), "r"), pclose);
	if (!pipe) return results;

	while (fgets(buffer.data(), buffer.size(), pipe.get()) != nullptr) {
		result += buffer.data();
	}

	std::stringstream ss(result);
	std::string line;
	while (std::getline(ss, line))
	{
		// Trim newline chars
		if (!line.empty() && line.back() == '\n') line.pop_back();
		if (!line.empty() && line.back() == '\r') line.pop_back();
		if (line.empty()) continue;

		// Find first space: split "code" and "Description"
		size_t splitPos = line.find(' ');
		if (splitPos != std::string::npos)
		{
			std::string code = line.substr(0, splitPos);
			std::string name = line.substr(splitPos + 1);

			// Trim potential leading whitespace from name
			size_t first = name.find_first_not_of(' ');
			if (first != std::string::npos) name = name.substr(first);

			results.push_back({ code, name });
		}
	}
	return results;
}
#endif

void GuiSystemSettings::addKeyboardOptions()
{
#if !WIN32
	std::string curLayout = SystemConf::getInstance()->get("system.kblayout");
	if (curLayout.empty())
		curLayout = "us";

	std::string curVariant = SystemConf::getInstance()->get("system.kbvariant");
	if (curVariant.empty())
		curVariant = "none";

	auto layoutList = std::make_shared<OptionListComponent<std::string>>(mWindow, _("KEYBOARD LAYOUT"), false);
	auto variantList = std::make_shared<OptionListComponent<std::string>>(mWindow, _("KEYBOARD VARIANT"), false);

	bool layoutFound = false;
	for (const auto& l : getScriptOutput("/usr/bin/batocera-keyboard list-layouts"))
	{
		bool isSelected = (l.first == curLayout);
		if (isSelected)
			layoutFound = true;

		layoutList->add(l.second, l.first, isSelected);
	}

	if (!layoutFound)
		layoutList->add(curLayout, curLayout, true);

	auto populateVariants = [variantList](const std::string& layout, const std::string& selected)
	{
		variantList->clear();
		bool noneSelected = (selected == "none");
		variantList->add(_("NONE"), "none", noneSelected);

		bool found = false;
		for (const auto& v : getScriptOutput("/usr/bin/batocera-keyboard list-variants " + layout))
		{
			bool isSelected = (v.first == selected);
			if (isSelected)
				found = true;

			variantList->add(v.second, v.first, isSelected);
		}

		if (!found && !noneSelected)
			variantList->selectFirstItem();

		variantList->invalidate();
	};

	populateVariants(curLayout, curVariant);
	layoutList->setSelectedChangedCallback([populateVariants](std::string layout) { populateVariants(layout, "none"); });

	std::string help = _("Select the physical keyboard layout. A reboot may be required for changes to take full effect.");
	addWithDescription(_("KEYBOARD LAYOUT"), help, layoutList);
	addWithDescription(_("KEYBOARD VARIANT"), help, variantList);

	addSaveFunc([this, layoutList, variantList]
	{
		if (!layoutList->changed() && !variantList->changed())
			return;

		std::string layout = layoutList->getSelected();
		std::string variant = variantList->getSelected();

		std::string cmd = "/usr/bin/batocera-keyboard set \"" + layout + "\" \"" + variant + "\"";
		if (system(cmd.c_str()) == 0)
		{
			SystemConf::getInstance()->set("system.kblayout", layout);
			SystemConf::getInstance()->set("system.kbvariant", variant);
			setVariable("reboot", true);
		}
	});
#endif
}

void GuiSystemSettings::addTimezoneOption()
{
	if (!ApiSystem::getInstance()->isScriptingSupported(ApiSystem::ScriptId::TIMEZONES))
		return;

	VectorEx<std::string> timezones = ApiSystem::getInstance()->getTimezones();
	if (timezones.size() == 0)
		return;

	std::string currentTZ = ApiSystem::getInstance()->getCurrentTimezone();
	if (currentTZ.empty() || !timezones.any([currentTZ](const std::string& tz) { return tz == currentTZ; }))
		currentTZ = "Europe/Paris";

	auto choices = std::make_shared<OptionListComponent<std::string>>(mWindow, _("SELECT YOUR TIME ZONE"), false);
	for (const auto& tz : timezones)
		choices->add(_(Utils::String::toUpper(tz).c_str()), tz, currentTZ == tz);

	addWithLabel(_("TIME ZONE"), choices);
	addSaveFunc([choices]
	{
		if (SystemConf::getInstance()->set("system.timezone", choices->getSelected()))
			ApiSystem::getInstance()->setTimezone(choices->getSelected());
	});
}

void GuiSystemSettings::addPowerAndAccessibilityOptions()
{
	// power saver
	auto powerSaver = std::make_shared<OptionListComponent<std::string>>(mWindow, _("POWER SAVING MODE"), false);
	powerSaver->addRange({ { _("DISABLED"), "disabled" },{ _("DEFAULT"), "default" },{ _("ENHANCED"), "enhanced" },{ _("INSTANT"), "instant" } }, Settings::PowerSaverMode());
	addWithDescription(_("POWER SAVING MODE"), _("Reduces power consumption when idle (useful for handhelds)."), powerSaver);
	addSaveFunc([powerSaver]
	{
		if (Settings::PowerSaverMode() != "instant" && powerSaver->getSelected() == "instant")
			Settings::getInstance()->setBool("EnableSounds", false);

		Settings::setPowerSaverMode(powerSaver->getSelected());
		PowerSaver::init();
	});

#if defined(_ENABLE_TTS_) || defined(WIN32)
	if (TextToSpeech::getInstance()->isAvailable())
	{
		auto tts = std::make_shared<SwitchComponent>(mWindow);
		tts->setState(Settings::getInstance()->getBool("TTS"));
		addWithLabel(_("SCREEN READER (TEXT TO SPEECH)"), tts);
		addSaveFunc([tts]
		{
			if (TextToSpeech::getInstance()->isEnabled() != tts->getState())
			{
				TextToSpeech::getInstance()->enable(tts->getState());
				Settings::getInstance()->setBool("TTS", tts->getState());
			}
		});
	}
#endif
}

void GuiSystemSettings::addUIModeOption()
{
	auto selection = std::make_shared<OptionListComponent<std::string>>(mWindow, _("USER INTERFACE MODE"), false);
	for (const auto& mode : UIModeController::getInstance()->getUIModes())
		selection->add(_(mode.c_str()), mode, Settings::getInstance()->getString("UIMode") == mode);

	addWithDescription(_("USER INTERFACE MODE"), _("Lock down certain config menus for use with guest users/kids."), selection);

	Window* window = mWindow;
	addSaveFunc([selection, window]
	{
		if (!selection->changed())
			return;

		std::string mode = selection->getSelected();
		if (mode == "Basic" || mode == "Full")
		{
			Settings::getInstance()->setString("UIMode", mode);
			return;
		}

		std::string msg = _("You are changing the user interface to a restricted mode:\nThis will hide most menu options to prevent changes to the system.\nTo unlock and return to the full user interface, enter this code:") + "\n";
		msg += "\"" + UIModeController::getInstance()->getFormattedPassKeyStr() + "\"\n\n";
		msg += _("Do you want to proceed?");

		window->pushGui(new GuiMsgBox(window, msg, _("YES"), [mode]
		{
			LOG(LogDebug) << "Setting user interface mode to " << mode;
			Settings::getInstance()->setString("UIMode", mode);
			Settings::getInstance()->saveFile();
		}, _("NO"), nullptr));
	});
}

void GuiSystemSettings::addIntegrationOptions()
{
#ifdef _ENABLE_KODI_
	if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::KODI))
		addEntry(_("KODI SETTINGS"), true, [this] { openKodiSettings(); });
#endif

	// ROMM : shows the RomM menu, and RomM games once this device is paired and synchronized
	Window* window = mWindow;
	addSwitch(_("ENABLE ROMM INTEGRATION"), Romm::CONF_ENABLED, false, [window]
	{
		window->postToUiThread([window] { GuiRommSettings::onIntegrationToggled(window); });
	});
}

void GuiSystemSettings::openKodiSettings()
{
	auto kodiGui = new GuiSettings(mWindow, _("KODI SETTINGS").c_str());
	kodiGui->addSwitch(_("ENABLE KODI"), "kodi.enabled", false);
	kodiGui->addSwitch(_("LAUNCH KODI AT BOOT"), "kodi.atstartup", false);
	mWindow->pushGui(kodiGui);
}

void GuiSystemSettings::addHardwareOptions()
{
#ifdef BATOCERA
	addGroup(_("HARDWARE"));
#endif

	addBrightnessOptions();

#ifdef BATOCERA
	addBatteryOption();
	addVideoOutputOptions();
#endif

	addAudioOptions();
	addScreenOptions();
	addDeviceOptions();
	addOverclockOption();

#ifdef BATOCERA
	addEntry(_("DMD"), true, [this] { openDmdSettings(); });
	addEntry(_("MULTISCREENS"), true, [this] { openMultiScreensSettings(); });
#endif
}

void GuiSystemSettings::addBrightnessOptions()
{
	std::vector<BrightnessDevice> brightnesses;
	if (!ApiSystem::getInstance()->getBrightness(brightnesses))
		return;

	int n = 0;
	for (auto brightness : brightnesses)
	{
		n++;
		auto slider = std::make_shared<SliderComponent>(mWindow, 1.f, 100.f, 1.f, "%");
		slider->setValue(brightness.value);
		slider->setOnValueChanged([n, brightness](const float& newVal)
		{
			BrightnessDevice updated = brightness;
			updated.value = (int)Math::round(newVal);
			ApiSystem::getInstance()->setBrightness(updated);

#if !WIN32
			std::string suffix = n > 1 ? std::to_string(n) : "";
			SystemConf::getInstance()->set("display.brightness" + suffix, std::to_string((int)Math::round(newVal)));
#endif
		});

		std::string suffix = n > 1 ? " " + std::to_string(n) : "";
		addWithLabel(_("BRIGHTNESS") + suffix, slider);
	}

	addSwitch(_("SHOW OVERLAY WHEN BRIGHTNESS CHANGES"), "BrightnessPopup", true);
}

void GuiSystemSettings::addBatteryOption()
{
#ifdef BATOCERA
	auto chargeModes = ApiSystem::getInstance()->getBatteryChargeModes();
	if (chargeModes.empty())
		return;

	std::string selected = SystemConf::getInstance()->get("system.battery.chargemode");
	if (selected.empty())
		selected = "auto";

	auto options = std::make_shared<OptionListComponent<std::string>>(mWindow, _("BATTERY CHARGING"), false);
	options->add(_("AUTO"), "auto", selected == "auto");
	for (const auto& mode : chargeModes)
	{
		if (mode == "fast")
			options->add(_("FAST"), mode, selected == mode);
		else if (mode == "standard")
			options->add(_("STANDARD"), mode, selected == mode);
		else if (mode == "longlife")
			options->add(_("LONG LIFE"), mode, selected == mode);
	}
	if (!options->hasSelection())
		options->selectFirstItem();

	addWithDescription(_("BATTERY CHARGING"), _("Long life charges to about 80% to slow battery wear."), options);
	addSaveFunc([options]
	{
		if (options->changed())
		{
			std::string mode = options->getSelected();
			SystemConf::getInstance()->set("system.battery.chargemode", mode == "auto" ? "" : mode);
			ApiSystem::getInstance()->setBatteryChargeMode(mode);
		}
	});
#endif
}

void GuiSystemSettings::addVideoOutputOptions()
{
#ifdef BATOCERA
	auto devices = ApiSystem::getInstance()->getAvailableVideoOutputDevices();
	if (devices.size())
	{
		auto options = std::make_shared<OptionListComponent<std::string>>(mWindow, _("VIDEO OUTPUT"), false);

		std::string current = SystemConf::getInstance()->get("global.videooutput");
		if (current.empty())
			current = "auto";

		bool found = false;
		for (const auto& device : devices)
		{
			options->add(device, device, current == device);
			if (current == device)
				found = true;
		}

		if (!found)
			options->add(current, current, true);

		addWithLabel(_("VIDEO OUTPUT"), options);
		addSaveFunc([this, options]
		{
			if (options->changed())
			{
				SystemConf::getInstance()->set("global.videooutput", options->getSelected());
				SystemConf::getInstance()->saveSystemConf();
				setVariable("exitreboot", true);
			}
		});
	}

	// es resolution
	if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::RESOLUTION))
	{
		auto videoModes = GuiMenu::createVideoResolutionModeOptionList(mWindow, "es", "resolution");
		addWithDescription(_("VIDEO MODE"), _("Sets the display's resolution for emulationstation."), videoModes);
		addSaveFunc([videoModes] { SystemConf::getInstance()->set("es.resolution", videoModes->getSelected()); });
	}
#endif
}

void GuiSystemSettings::addAudioOptions()
{
	if (!ApiSystem::getInstance()->isScriptingSupported(ApiSystem::AUDIODEVICE))
		return;

	// Remplit une liste à partir de lignes "id<TAB>mot<TAB>mot..."
	auto fill = [](OptionListComponent<std::string>* list, const std::vector<std::string>& items,
		const std::string& selected, bool isProfile)
	{
		bool found = false;
		for (const auto& item : items)
		{
			std::vector<std::string> tokens = Utils::String::split(item, '\t');
			const bool isSelected = selected == tokens.at(0);
			if (isSelected)
				found = true;

			if (tokens.size() < 2)
			{
				list->add(item, item, isSelected);
				continue;
			}

			// Profils bluetooth : le token "bluez_card" n'est pas affiché
			const size_t first = isProfile && tokens.at(1).find("bluez_card") != std::string::npos ? 2 : 1;

			std::string name;
			for (size_t i = first; i < tokens.size(); i++)
			{
				// Pour les périphériques, les deux premiers mots sont collés, comme à l'origine
				if (i > (isProfile ? first : 2))
					name += " ";

				name += tokens.at(i);
			}

			list->add(name, tokens.at(0), isSelected);
		}

		if (!found)
			list->add(selected, selected, true);
	};

	// audio device
	auto devices = std::make_shared<OptionListComponent<std::string>>(mWindow, _("AUDIO OUTPUT"), false);

	std::string device = SystemConf::getInstance()->get("audio.device");
	if (device.empty())
		device = "auto";

	auto fillDevices = [fill, device](OptionListComponent<std::string>* list, const std::vector<std::string>& items) { fill(list, items, device, false); };
	fillDevices(devices.get(), {});
	devices->populateAsync<std::vector<std::string>>([] { return ApiSystem::getInstance()->getAvailableAudioOutputDevices(); }, fillDevices);

	addWithLabel(_("AUDIO OUTPUT"), devices);
	addSaveFunc([devices]
	{
		if (devices->changed())
		{
			SystemConf::getInstance()->set("audio.device", devices->getSelected());
			ApiSystem::getInstance()->setAudioOutputDevice(devices->getSelected());
		}
		SystemConf::getInstance()->saveSystemConf();
	});

	// audio profile
	auto profiles = std::make_shared<OptionListComponent<std::string>>(mWindow, _("AUDIO PROFILE"), false);

	std::string profile = SystemConf::getInstance()->get("audio.profile");
	if (profile.empty())
		profile = "auto";

	auto fillProfiles = [fill, profile](OptionListComponent<std::string>* list, const std::vector<std::string>& items) { fill(list, items, profile, true); };
	fillProfiles(profiles.get(), {});
	profiles->populateAsync<std::vector<std::string>>([] { return ApiSystem::getInstance()->getAvailableAudioOutputProfiles(); }, fillProfiles);

	addWithDescription(_("AUDIO PROFILE"), _("Available options can change depending on current audio output."), profiles);
	addSaveFunc([profiles]
	{
		if (profiles->changed())
		{
			SystemConf::getInstance()->set("audio.profile", profiles->getSelected());
			ApiSystem::getInstance()->setAudioOutputProfile(profiles->getSelected());
		}
		SystemConf::getInstance()->saveSystemConf();
	});
}

void GuiSystemSettings::addScreenOptions()
{
#ifdef BATOCERA
	// video rotation
	auto rotation = std::make_shared<OptionListComponent<std::string>>(mWindow, _("SCREEN ROTATION"), false);

	std::string selectedRotation = SystemConf::getInstance()->get("display.rotate");
	if (selectedRotation.empty())
		selectedRotation = "auto";

	rotation->add(_("AUTO"), "auto", selectedRotation == "auto");
	rotation->add(_("0 DEGREES"), "0", selectedRotation == "0");
	rotation->add(_("90 DEGREES"), "1", selectedRotation == "1");
	rotation->add(_("180 DEGREES"), "2", selectedRotation == "2");
	rotation->add(_("270 DEGREES"), "3", selectedRotation == "3");

	addWithLabel(_("SCREEN ROTATION"), rotation);
	addSaveFunc([this, rotation]
	{
		if (rotation->changed())
		{
			SystemConf::getInstance()->set("display.rotate", rotation->getSelected());
			SystemConf::getInstance()->saveSystemConf();
			setVariable("exitreboot", true);
		}
	});

	if (ApiSystem::getInstance()->isHdrSupported())
		addSwitch(_("HDR"), _("Allows HDR content such as Moonlight HDR streams to the display."), "display.hdr", false, [this] { setVariable("exitreboot", true); });

	if (ApiSystem::getInstance()->isVrrSupported())
	{
		auto vrr = std::make_shared<SwitchComponent>(mWindow);
		vrr->setState(SystemConf::getInstance()->getBool("display.vrr", true));
		addWithDescription(_("VARIABLE REFRESH RATE"), _("Lets the display follow the frame rate. Turn off if the screen flickers."), vrr);
		addSaveFunc([this, vrr]
		{
			if (vrr->getState() != SystemConf::getInstance()->getBool("display.vrr", true))
			{
				SystemConf::getInstance()->set("display.vrr", vrr->getState() ? "1" : "0");
				setVariable("exitreboot", true);
			}
		});
	}

	// splash
	auto splash = std::make_shared<OptionListComponent<std::string>>(mWindow, _("BOOT SPLASH"), false);

	std::string enabled = SystemConf::getInstance()->get("splash.screen.enabled");
	std::string sound = SystemConf::getInstance()->get("splash.screen.sound");

	std::string selectedSplash = "auto";
	if (enabled == "1")
		selectedSplash = sound == "0" ? "silentsplash" : "splash";
	else if (enabled == "0")
		selectedSplash = "nosplash";

	splash->add(_("AUTO"), "auto", selectedSplash == "auto");
	splash->add(_("DEFAULT VIDEO/USER SET SPLASH"), "splash", selectedSplash == "splash");
	splash->add(_("SILENT VIDEO/USER SET SPLASH"), "silentsplash", selectedSplash == "silentsplash");
	splash->add(_("BATOCERA SPLASH IMAGE"), "nosplash", selectedSplash == "nosplash");

	addWithLabel(_("SPLASH SETTING"), splash);
	addSaveFunc([splash]
	{
		if (!splash->changed())
			return;

		const std::string value = splash->getSelected();
		if (value == "auto")
			SystemConf::getInstance()->set("splash.screen.enabled", "");
		else if (value == "nosplash")
			SystemConf::getInstance()->set("splash.screen.enabled", "0");
		else
		{
			SystemConf::getInstance()->set("splash.screen.enabled", "1");
			SystemConf::getInstance()->set("splash.screen.sound", value == "silentsplash" ? "0" : "1");
		}
		SystemConf::getInstance()->saveSystemConf();
	});
#else
	if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::GAMESETTINGS))
		return;

	// Retroachievements
	if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::RETROACHIVEMENTS))
		addEntry(_("RETROACHIEVEMENTS SETTINGS"), true, [this] { openRetroachievementsSettings(); });

	if (SystemData::isNetplayActivated() && ApiSystem::getInstance()->isScriptingSupported(ApiSystem::NETPLAY))
		addEntry(_("NETPLAY SETTINGS"), true, [this] { openNetplaySettings(); }, "iconNetplay");

	if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::BIOSINFORMATION))
	{
		addEntry(_("MISSING BIOS CHECK"), true, [this] { openMissingBiosSettings(); });
		addSwitch(_("CHECK BIOS FILES BEFORE RUNNING A GAME"), "CheckBiosesAtLaunch", true);
	}
#endif
}

void GuiSystemSettings::addDeviceOptions()
{
#if ODROIDGOA || GAMEFORCE || RK3326
	// multimedia keys
	auto keys = std::make_shared<OptionListComponent<std::string>>(mWindow, _("MULTIMEDIA KEYS"));
	const std::string keysEnabled = SystemConf::getInstance()->get("system.multimediakeys.enabled");
	keys->add(_("AUTO"), "auto", keysEnabled != "0" && keysEnabled != "1");
	keys->add(_("ON"), "1", keysEnabled == "1");
	keys->add(_("OFF"), "0", keysEnabled == "0");
	addWithLabel(_("MULTIMEDIA KEYS"), keys);
	addSaveFunc([this, keys]
	{
		if (keys->changed())
		{
			SystemConf::getInstance()->set("system.multimediakeys.enabled", keys->getSelected());
			setVariable("reboot", true);
		}
	});
#endif

#if GAMEFORCE
	auto buttonColor = std::make_shared<OptionListComponent<std::string>>(mWindow, _("BUTTON LED COLOR"));
	const std::string color = SystemConf::getInstance()->get("color_rgb");
	buttonColor->add(_("off"), "off", color == "off" || color == "");
	buttonColor->add(_("red"), "red", color == "red");
	buttonColor->add(_("green"), "green", color == "green");
	buttonColor->add(_("blue"), "blue", color == "blue");
	buttonColor->add(_("white"), "white", color == "white");
	buttonColor->add(_("purple"), "purple", color == "purple");
	buttonColor->add(_("yellow"), "yellow", color == "yellow");
	buttonColor->add(_("cyan"), "cyan", color == "cyan");
	addWithLabel(_("BUTTON LED COLOR"), buttonColor);
	addSaveFunc([buttonColor]
	{
		if (buttonColor->changed())
		{
			ApiSystem::getInstance()->setButtonColorGameForce(buttonColor->getSelected());
			SystemConf::getInstance()->set("color_rgb", buttonColor->getSelected());
		}
	});

	auto powerLed = std::make_shared<OptionListComponent<std::string>>(mWindow, _("POWER LED COLOR"));
	const std::string led = SystemConf::getInstance()->get("option_powerled");
	powerLed->add(_("heartbeat"), "heartbeat", led == "heartbeat" || led == "");
	powerLed->add(_("off"), "off", led == "off");
	powerLed->add(_("on"), "on", led == "on");
	addWithLabel(_("POWER LED COLOR"), powerLed);
	addSaveFunc([powerLed]
	{
		if (powerLed->changed())
		{
			ApiSystem::getInstance()->setPowerLedGameForce(powerLed->getSelected());
			SystemConf::getInstance()->set("option_powerled", powerLed->getSelected());
		}
	});
#endif

#if RK3326
	if (Utils::FileSystem::exists("/sys/class/leds/keros::ambient"))
	{
		auto ambientColor = std::make_shared<OptionListComponent<std::string>>(mWindow, _("BUTTON LED COLOR"));
		const std::string rgb = SystemConf::getInstance()->get("color_rgb");
		ambientColor->add(_("off"), "off", rgb == "off" || rgb == "");
		ambientColor->add(_("red"), "red", rgb == "red");
		ambientColor->add(_("yellow"), "yellow", rgb == "yellow");
		ambientColor->add(_("green"), "green", rgb == "green");
		ambientColor->add(_("cyan"), "cyan", rgb == "cyan");
		ambientColor->add(_("blue"), "blue", rgb == "blue");
		ambientColor->add(_("purple"), "purple", rgb == "purple");
		ambientColor->add(_("white"), "white", rgb == "white");
		addWithLabel(_("BUTTON LED COLOR"), ambientColor);
		addSaveFunc([ambientColor]
		{
			if (ambientColor->changed())
			{
				ApiSystem::getInstance()->setButtonColorR36Ultra(ambientColor->getSelected());
				SystemConf::getInstance()->set("color_rgb", ambientColor->getSelected());
			}
		});
	}

	auto powerLedR36 = std::make_shared<OptionListComponent<std::string>>(mWindow, _("POWER LED COLOR"));
	const std::string ledR36 = SystemConf::getInstance()->get("option_powerled");
	powerLedR36->add(_("on"), "on", ledR36 == "on" || ledR36 == "");
	powerLedR36->add(_("off"), "off", ledR36 == "off");
	addWithLabel(_("POWER LED COLOR"), powerLedR36);
	addSaveFunc([powerLedR36]
	{
		if (powerLedR36->changed())
		{
			ApiSystem::getInstance()->setPowerLedR36(powerLedR36->getSelected());
			SystemConf::getInstance()->set("option_powerled", powerLedR36->getSelected());
		}
	});
#endif
}

void GuiSystemSettings::addOverclockOption()
{
	// Overclock choice, only when the device offers more than the default
	if (!ApiSystem::getInstance()->isScriptingSupported(ApiSystem::OVERCLOCK))
		return;

	auto available = ApiSystem::getInstance()->getAvailableOverclocking();
	if (available.size() <= 1)
		return;

	auto choice = std::make_shared<OptionListComponent<std::string>>(mWindow, _("OVERCLOCK"), false);

	std::string current = Settings::getInstance()->getString("Overclock");
	if (current.empty())
		current = "none";

	bool isOneSet = false;
	for (const auto& line : available)
	{
		std::vector<std::string> tokens = Utils::String::split(line, ' ');
		if (tokens.size() < 2)
			continue;

		std::string name = tokens.at(1);
		for (size_t i = 2; i < tokens.size(); i++)
			name += " " + tokens.at(i);

		bool isSet = current == tokens.at(0);
		if (isSet)
			isOneSet = true;

		if (name == "NONE" || name == "none")
			name = _("NONE");

		choice->add(name, tokens.at(0), isSet);
	}

	if (!isOneSet)
		choice->add(current == "none" ? _("NONE") : current, current, true);

	addWithLabel(_("OVERCLOCK"), choice);
	addSaveFunc([this, choice]
	{
		if (choice->changed() && Settings::getInstance()->setString("Overclock", choice->getSelected()))
		{
			ApiSystem::getInstance()->setOverclock(choice->getSelected());
			setVariable("reboot", true);
		}
	});
}

void GuiSystemSettings::addStorageOptions()
{
#ifdef BATOCERA
	addGroup(_("STORAGE"));
	addStorageDeviceOption();

	if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::BACKUP))
		addEntry(_("BACKUP USER DATA"), true, [this] { mWindow->pushGui(new GuiBackupStart(mWindow)); });

	if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::INSTALL))
		addEntry(_("INSTALL ON A NEW DISK"), true, [this] { mWindow->pushGui(new GuiInstallStart(mWindow)); });

	addEntry(_("EJECT AN EXTRA DISK"), true, [this] { openUnmountDriveSettings(); });

	addExternalDiskFormatOption();
#endif
}

void GuiSystemSettings::addStorageDeviceOption()
{
#ifdef BATOCERA
	auto storages = ApiSystem::getInstance()->getAvailableStorageDevices();
	if (storages.size() == 0)
		return;

	std::string selected = ApiSystem::getInstance()->getCurrentStorage();
	auto options = std::make_shared<OptionListComponent<std::string>>(mWindow, _("STORAGE DEVICE"), false);

	auto joinFrom = [](const std::vector<std::string>& tokens, size_t first)
	{
		std::string name;
		for (size_t i = first; i < tokens.size(); i++)
		{
			if (i > first)
				name += " ";

			name += tokens.at(i);
		}
		return name;
	};

	for (const auto& storage : storages)
	{
		std::vector<std::string> tokens = Utils::String::split(storage, ' ');

		if (Utils::String::startsWith(storage, "DEV"))
		{
			if (tokens.size() >= 3)
				options->add(joinFrom(tokens, 2), storage, selected == "DEV " + tokens.at(1));
		}
		else if (tokens.size() == 1)
			options->add(storage, storage, selected == storage);
		else
			options->add(_(joinFrom(tokens, 1).c_str()), tokens.at(0), selected == tokens.at(0));
	}

	addWithLabel(_("STORAGE DEVICE"), options);
	addSaveFunc([this, options]
	{
		if (options->changed())
		{
			ApiSystem::getInstance()->setStorage(options->getSelected());
			setVariable("reboot", true);
		}
	});
#endif
}

void GuiSystemSettings::addExternalDiskFormatOption()
{
#ifdef BATOCERA
	auto options = std::make_shared<OptionListComponent<std::string>>(mWindow, _("EXTRA DRIVE FILESYSTEM TYPE"), false);

	// Load saved preference (default to btrfs)
	std::string selected = SystemConf::getInstance()->get("system.external_disk_format");
	if (selected.empty())
		selected = "btrfs";

	std::vector<std::string> fstypes = ApiSystem::getInstance()->getFormatFileSystems();
	if (fstypes.empty())
		fstypes = { "ext4", "btrfs", "exfat" };

	for (const auto& fs : fstypes)
		options->add(Utils::String::toUpper(fs), fs, selected == fs);

	if (!options->hasSelection())
		options->selectFirstItem();

	addWithLabel(_("EXTRA DRIVE FILESYSTEM TYPE"), options);
	addSaveFunc([options]
	{
		if (options->changed())
		{
			SystemConf::getInstance()->set("system.external_disk_format", options->getSelected());
			SystemConf::getInstance()->saveSystemConf();
		}
	});
#endif
}

void GuiSystemSettings::addAdvancedOptions()
{
	const bool isFullUI = UIModeController::getInstance()->isUIModeFull();

#ifdef BATOCERA
	addGroup(_("ADVANCED"));

	if (isFullUI && ApiSystem::getInstance()->isScriptingSupported(ApiSystem::SERVICES))
		addEntry(_("SERVICES"), true, [this] { openServicesSettings(); });

	addEntry(_("SECURITY"), true, [this] { openSecuritySettings(); });
#else
	if (isFullUI)
	{
		addGroup(_("ADVANCED"));

		if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::SERVICES) && ApiSystem::getInstance()->getServices().size())
			addEntry(_("SERVICES"), true, [this] { openServicesSettings(); });
	}
#endif

	// Developer options
	if (isFullUI)
		addEntry(_("FRONTEND DEVELOPER OPTIONS"), true, [this] { openDeveloperSettings(); });
}

void GuiSystemSettings::openSecuritySettings()
{
#ifdef BATOCERA
	auto securityGui = new GuiSettings(mWindow, _("SECURITY").c_str());

	auto securityEnabled = std::make_shared<SwitchComponent>(mWindow);
	securityEnabled->setState(SystemConf::getInstance()->get("system.security.enabled") == "1");
	securityGui->addWithDescription(_("ENFORCE SECURITY"), _("Require a password for accessing the network share."), securityEnabled);

	auto theme = ThemeData::getMenuTheme();
	auto rootPassword = std::make_shared<TextComponent>(mWindow, ApiSystem::getInstance()->getRootPassword(), theme->Text.font, theme->Text.color);
	securityGui->addWithLabel(_("ROOT PASSWORD"), rootPassword);

	auto cpuMitigations = std::make_shared<SwitchComponent>(mWindow);
	cpuMitigations->setState(ApiSystem::getInstance()->areCpuMitigationsEnabled());
	securityGui->addWithDescription(
		_("CPU SECURITY MITIGATIONS"),
		_("Disabling mitigations may improve performance on some systems at the cost of reduced protection against certain CPU vulnerabilities."),
		cpuMitigations);

	securityGui->addSaveFunc([this, securityEnabled]
	{
		if (securityEnabled->changed())
		{
			SystemConf::getInstance()->set("system.security.enabled", securityEnabled->getState() ? "1" : "0");
			SystemConf::getInstance()->saveSystemConf();
			setVariable("reboot", true);
		}
	});

	securityGui->addSaveFunc([this, cpuMitigations]
	{
		if (cpuMitigations->changed() && ApiSystem::getInstance()->setCpuMitigationsEnabled(cpuMitigations->getState()))
			setVariable("reboot", true);
	});

	mWindow->pushGui(securityGui);
#endif
}

void GuiSystemSettings::applyChanges()
{
	if (getVariable("exitreboot") && Settings::getInstance()->getBool("ExitOnRebootRequired"))
	{
		Utils::Platform::quitES(Utils::Platform::QuitMode::QUIT);
		return;
	}

	Window* window = mWindow;
	GuiMenu* parentMenu = mParentMenu;

	if (getVariable("reboot") || getVariable("exitreboot"))
		window->displayNotificationMessage(_U("\uF011  ") + _("REBOOT REQUIRED TO APPLY THE NEW CONFIGURATION"));

	if (getVariable("reloadGuiMenu"))
	{
		delete parentMenu;
		window->pushGui(new GuiMenu(window, false));
	}
}

void GuiSystemSettings::openDeveloperSettings()
{
	mWindow->pushGui(new GuiDeveloperSettings(mWindow));
}


void GuiSystemSettings::openServicesSettings()
{
	auto s = new GuiSettings(mWindow, _("SERVICES").c_str());

	auto services = ApiSystem::getInstance()->getServices();
	for (unsigned int i = 0; i < services.size(); i++) {
		auto service_enabled = std::make_shared<SwitchComponent>(mWindow);
		service_enabled->setState(services[i].enabled);
		s->addWithLabel(services[i].name, service_enabled);
		service_enabled->setOnChangedCallback([services, i, service_enabled]()
			{
				ApiSystem::getInstance()->enableService(services[i].name, service_enabled->getState());
			});
	}

	mWindow->pushGui(s);
}

void GuiSystemSettings::openRetroachievementsSettings()
{
	mWindow->pushGui(new GuiRetroAchievementsSettings(mWindow));
}

void GuiSystemSettings::openNetplaySettings()
{
	mWindow->pushGui(new GuiNetPlaySettings(mWindow));
}

void GuiSystemSettings::openSystemInformations()
{
	mWindow->pushGui(new GuiSystemInformation(mWindow));
}

void GuiSystemSettings::openMissingBiosSettings()
{
	GuiBios::show(mWindow);
}

void GuiSystemSettings::openUnmountDriveSettings()
{
	mWindow->pushGui(new GuiUnmountDriveSettings(mWindow));
}

void GuiSystemSettings::openDmdSettings()
{
	mWindow->pushGui(new GuiDmdSettings(mWindow));
}

void GuiSystemSettings::openMultiScreensSettings()
{
	mWindow->pushGui(new GuiMultiScreensSettings(mWindow));
}