#include "GuiMultiScreensSettings.h"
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

GuiMultiScreensSettings::GuiMultiScreensSettings(Window* window) : GuiSettings(window, _("MULTISCREENS").c_str())
{
	addGroup(_("BACKGLASS / INFORMATION SCREEN"));

	// video device2
	std::vector<std::string> availableVideo2 = ApiSystem::getInstance()->getAvailableVideoOutputDevices();
	if (availableVideo2.size())
	{
		if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::BACKGLASS)) 
		{
			// theme
			auto themes = ApiSystem::getInstance()->backglassThemes();
			auto selectedTheme = SystemConf::getInstance()->get("backglass.theme");
			auto theme = std::make_shared<OptionListComponent<std::string> >(mWindow, _("THEME"), false);

			std::vector<std::string> themeList;
			for (auto it = themes.begin(); it != themes.end(); it++)
				themeList.push_back(*it);
			std::sort(themeList.begin(), themeList.end(), [](const std::string& a, const std::string& b) -> bool { return Utils::String::toLower(a).compare(Utils::String::toLower(b)) < 0; });

			theme->add(_("AUTO"), "auto", selectedTheme == "" || selectedTheme == "auto");
			for (auto themeName : themeList)
				theme->add(themeName, themeName, themeName == selectedTheme);

			addWithLabel(_("THEME"), theme);
			addSaveFunc([theme]
			{
				std::string oldTheme = SystemConf::getInstance()->get("backglass.theme");
				if (oldTheme != theme->getSelected()) {
					SystemConf::getInstance()->set("backglass.theme", theme->getSelected());
					SystemConf::getInstance()->saveSystemConf();
					ApiSystem::getInstance()->restartBackglass();
				}
			});
		}

		auto optionsVideo2 = std::make_shared<OptionListComponent<std::string> >(mWindow, _("VIDEO OUTPUT"), false);
		std::string currentDevice2 = SystemConf::getInstance()->get("global.videooutput2");
		std::string currentDevice = SystemConf::getInstance()->get("global.videooutput");
		if (currentDevice2.empty()) 
			currentDevice2 = "auto";

		bool vfound = false;
		for (auto it = availableVideo2.begin(); it != availableVideo2.end(); it++)
		{
			if (currentDevice == (*it)) continue; // ignore the device of the first screen
			optionsVideo2->add((*it), (*it), currentDevice2 == (*it));
			if (currentDevice2 == (*it))
				vfound = true;
		}

		if (!vfound && currentDevice2 != "none")
			optionsVideo2->add(currentDevice2, currentDevice2, true);

		// add the none value
		optionsVideo2->add(_("NONE"), "none", currentDevice2 == "none");

		addWithLabel(_("VIDEO OUTPUT"), optionsVideo2);
		addSaveFunc([this, optionsVideo2, currentDevice2]
			{
				if (optionsVideo2->changed())
				{
					SystemConf::getInstance()->set("global.videooutput2", optionsVideo2->getSelected());
					SystemConf::getInstance()->saveSystemConf();
					setVariable("exitreboot", true);
				}
			});

		// video resolution2
		if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::RESOLUTION)) 
		{
			auto videoModeOptionList2 = createVideoResolutionModeOptionList(mWindow, SystemConf::getInstance()->get("es.resolution2"), optionsVideo2->getSelected() == "auto" ? "none" : optionsVideo2->getSelected());
			addWithDescription(_("VIDEO MODE"), _("Sets the display's resolution."), videoModeOptionList2);
			addSaveFunc([this, videoModeOptionList2]
			{
				if (videoModeOptionList2->changed()) 
				{
					SystemConf::getInstance()->set("es.resolution2", videoModeOptionList2->getSelected());
					SystemConf::getInstance()->saveSystemConf();
					setVariable("exitreboot", true);
				}
			});
		}

		// video rotation2
		auto optionsRotation2 = std::make_shared<OptionListComponent<std::string> >(mWindow, _("ROTATION"), false);

		std::string selectedRotation2 = SystemConf::getInstance()->get("display.rotate2");
		if (selectedRotation2.empty())
			selectedRotation2 = "auto";

		optionsRotation2->add(_("AUTO"), "auto", selectedRotation2 == "auto");
		optionsRotation2->add(_("0 DEGREES"), "0", selectedRotation2 == "0");
		optionsRotation2->add(_("90 DEGREES"), "1", selectedRotation2 == "1");
		optionsRotation2->add(_("180 DEGREES"), "2", selectedRotation2 == "2");
		optionsRotation2->add(_("270 DEGREES"), "3", selectedRotation2 == "3");

		addWithLabel(_("SCREEN ROTATION"), optionsRotation2);

		addSaveFunc([this, optionsRotation2, selectedRotation2]
		{
			if (optionsRotation2->changed()) {
				SystemConf::getInstance()->set("display.rotate2", optionsRotation2->getSelected());
				SystemConf::getInstance()->saveSystemConf();
				setVariable("exitreboot", true);
			}
		});
	}

	addGroup(_("DMD SCREEN"));

	// video device3
	std::vector<std::string> availableVideo3 = ApiSystem::getInstance()->getAvailableVideoOutputDevices();
	if (availableVideo3.size())
	{
		auto optionsVideo3 = std::make_shared<OptionListComponent<std::string> >(mWindow, _("VIDEO OUTPUT"), false);
		std::string currentDevice3 = SystemConf::getInstance()->get("global.videooutput3");
		std::string currentDevice = SystemConf::getInstance()->get("global.videooutput");
		if (currentDevice3.empty()) currentDevice3 = "auto";

		bool vfound = false;
		for (auto it = availableVideo3.begin(); it != availableVideo3.end(); it++)
		{
			if (currentDevice == (*it)) continue; // ignore the device of the first screen
			optionsVideo3->add((*it), (*it), currentDevice3 == (*it));
			if (currentDevice3 == (*it))
				vfound = true;
		}

		if (!vfound)
			optionsVideo3->add(currentDevice3, currentDevice3, true);

		addWithLabel(_("VIDEO OUTPUT"), optionsVideo3);
		addSaveFunc([this, optionsVideo3, currentDevice3]
			{
				if (optionsVideo3->changed())
				{
					SystemConf::getInstance()->set("global.videooutput3", optionsVideo3->getSelected());
					SystemConf::getInstance()->saveSystemConf();
					setVariable("exitreboot", true);
				}
			});

		// video resolution3
		if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::RESOLUTION)) {
			auto videoModeOptionList3 = createVideoResolutionModeOptionList(mWindow, SystemConf::getInstance()->get("es.resolution3"), optionsVideo3->getSelected() == "auto" ? "none" : optionsVideo3->getSelected());
			addWithDescription(_("VIDEO MODE"), _("Sets the display's resolution."), videoModeOptionList3);
			addSaveFunc([this, videoModeOptionList3] 
			{
				if (videoModeOptionList3->changed()) 
				{
					SystemConf::getInstance()->set("es.resolution3", videoModeOptionList3->getSelected());
					SystemConf::getInstance()->saveSystemConf();
					setVariable("exitreboot", true);
				}
			});
		}

		// video rotation3
		auto optionsRotation3 = std::make_shared<OptionListComponent<std::string> >(mWindow, _("ROTATION"), false);

		std::string selectedRotation3 = SystemConf::getInstance()->get("display.rotate3");
		if (selectedRotation3.empty())
			selectedRotation3 = "auto";

		optionsRotation3->add(_("AUTO"), "auto", selectedRotation3 == "auto");
		optionsRotation3->add(_("0 DEGREES"), "0", selectedRotation3 == "0");
		optionsRotation3->add(_("90 DEGREES"), "1", selectedRotation3 == "1");
		optionsRotation3->add(_("180 DEGREES"), "2", selectedRotation3 == "2");
		optionsRotation3->add(_("270 DEGREES"), "3", selectedRotation3 == "3");

		addWithLabel(_("SCREEN ROTATION"), optionsRotation3);

		addSaveFunc([this, optionsRotation3, selectedRotation3]
		{
			if (optionsRotation3->changed())
			{
				SystemConf::getInstance()->set("display.rotate3", optionsRotation3->getSelected());
				SystemConf::getInstance()->saveSystemConf();
				setVariable("exitreboot", true);
			}
		});
	}

	onFinalize([&, window]
	{
		if (getVariable("exitreboot") && Settings::getInstance()->getBool("ExitOnRebootRequired"))
		{
			Utils::Platform::quitES(Utils::Platform::QuitMode::QUIT);
			return;
		}
	});
}
