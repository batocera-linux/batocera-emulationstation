#include "guis/GuiUpdatesSettings.h"

#include "guis/GuiMenu.h"
#include "guis/GuiMsgBox.h"
#include "guis/GuiUpdate.h"
#include "guis/GuiBatoceraStore.h"
#include "guis/GuiThemeInstaller.h"
#include "guis/GuiBezelInstaller.h"
#include "components/OptionListComponent.h"
#include "components/SwitchComponent.h"
#include "components/TextComponent.h"
#include "utils/Platform.h"
#include "ApiSystem.h"
#include "LocaleES.h"
#include "SystemConf.h"
#include "ThemeData.h"
#include "Window.h"

GuiUpdatesSettings::GuiUpdatesSettings(Window* window, bool selectTorrentService)
	: GuiSettings(window, _("UPDATES & DOWNLOADS").c_str())
{
	addDownloadOptions();

	if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::UPGRADE))
		addSoftwareUpdateOptions();

	if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::UPGRADEVIATORRENT))
		addTorrentOptions(selectTorrentService);
}

void GuiUpdatesSettings::addDownloadOptions()
{
	addGroup(_("DOWNLOADS"));

	if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::BATOCERASTORE))
	{
		addEntry(_("CONTENT DOWNLOADER"), true, [this]
		{
			if (checkNetwork())
				mWindow->pushGui(new GuiBatoceraStore(mWindow));
		});
	}

	// Themes installer/browser
	if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::THEMESDOWNLOADER))
	{
		addEntry(_("THEMES"), true, [this]
		{
			if (checkNetwork())
				mWindow->pushGui(new GuiThemeInstaller(mWindow));
		});
	}

	// integration with theBezelProject
	if (ApiSystem::getInstance()->isScriptingSupported(ApiSystem::DECORATIONS) && ApiSystem::getInstance()->isScriptingSupported(ApiSystem::THEBEZELPROJECT))
	{
		addEntry(_("THE BEZEL PROJECT"), true, [this]
		{
			if (checkNetwork())
				mWindow->pushGui(new GuiBezelInstaller(mWindow));
		});
	}
}

void GuiUpdatesSettings::addSoftwareUpdateOptions()
{
	addGroup(_("SOFTWARE UPDATES"));

	// Enable updates
	addSwitch(_("CHECK FOR UPDATES"), "updates.enabled", false);

#if BATOCERA
	const std::string betaName = "butterfly";
#else
	const std::string betaName = "beta";
#endif

	auto updatesTypeList = std::make_shared<OptionListComponent<std::string>>(mWindow, _("UPDATE TYPE"), false);
	std::string updatesType = SystemConf::getInstance()->get("updates.type");

#if WIN32
	if (updatesType == "unstable")
		updatesTypeList->add("unstable", "unstable", true);
	else
#endif
		if (updatesType != betaName)
			updatesType = "stable";

	updatesTypeList->add("stable", "stable", updatesType == "stable");
	updatesTypeList->add(betaName, betaName, updatesType == betaName);

	addWithLabel(_("UPDATE TYPE"), updatesTypeList);
	updatesTypeList->setSelectedChangedCallback([](std::string name)
	{
		if (SystemConf::getInstance()->set("updates.type", name))
			SystemConf::getInstance()->saveSystemConf();
	});

#if BATOCERA
	std::string update_architecture;
	if (ApiSystem::getInstance()->canArchitectureUpdate(update_architecture))
	{
		auto architectureSwitch = std::make_shared<SwitchComponent>(mWindow);
		architectureSwitch->setState(SystemConf::getInstance()->get("updates.architecture") == "1");
		addWithLabel(_("ARCHITECTURE UPDATE") + " (" + update_architecture + ")", architectureSwitch);

		// Pointeur brut : capturer le shared_ptr créerait un cycle
		SwitchComponent* sw = architectureSwitch.get();
		architectureSwitch->setOnChangedCallback([sw]
		{
			SystemConf::getInstance()->set("updates.architecture", sw->getState() ? "1" : "");
			SystemConf::getInstance()->saveSystemConf();
		});
	}
#endif

	// Start update
	addEntry(GuiUpdate::state == GuiUpdateState::State::UPDATE_READY ? _("APPLY UPDATE") : _("START UPDATE"), true, [this]
	{
		if (GuiUpdate::state == GuiUpdateState::State::UPDATE_READY)
			Utils::Platform::quitES(Utils::Platform::QuitMode::RESTART);
		else if (GuiUpdate::state == GuiUpdateState::State::UPDATER_RUNNING)
			mWindow->pushGui(new GuiMsgBox(mWindow, _("UPDATER IS ALREADY RUNNING")));
		else if (checkNetwork())
			mWindow->pushGui(new GuiUpdate(mWindow));
	});

	// Start manual update
	if (ApiSystem::getInstance()->canLocalUpdate())
	{
		Window* window = mWindow;
		addEntry(_("START LOCAL MEDIA UPDATE"), false, [window]
		{
			window->pushGui(new GuiMsgBox(window, _("REALLY UPDATE FROM LOCAL MEDIA?"),
				_("YES"), [window] { new ThreadedUpdater(window, "LOCAL"); },
				_("NO"), nullptr));
		});
	}
}

void GuiUpdatesSettings::addTorrentOptions(bool selectTorrentService)
{
	addGroup(_("SOFTWARE UPDATES VIA TORRENT"));

	// server
	bool serviceEnabled = false;
	for (const auto& service : ApiSystem::getInstance()->getServices())
		if (service.enabled && service.name == "batocera_torrent")
			serviceEnabled = true;

	auto serverSwitch = std::make_shared<SwitchComponent>(mWindow);
	serverSwitch->setState(serviceEnabled);
	addWithLabel(_("SHARE UPDATES VIA TORRENT"), serverSwitch, selectTorrentService);

	// Le shared_ptr est capturé comme à l'origine : il garde le switch (et cette lambda)
	// en vie pendant le delete de la fenêtre.
	serverSwitch->setOnChangedCallback([this, serviceEnabled, serverSwitch]
	{
		const bool enable = serverSwitch->getState();
		if (enable == serviceEnabled)
			return;

		ApiSystem::getInstance()->enableService("batocera_torrent", enable);
		mWindow->displayNotificationMessage(_U("\uF011  ") + (enable ? _("Torrent update service started") : _("Torrent update service stopped")));

		// Copies locales : this n'est plus valide après le delete
		Window* window = mWindow;
		delete this;
		window->pushGui(new GuiUpdatesSettings(window, true));
	});

	// menu in case the service is up
	if (!serviceEnabled)
		return;

	std::string status = ApiSystem::getInstance()->torrentStatus();
	auto theme = ThemeData::getMenuTheme();
	auto statusText = std::make_shared<TextComponent>(mWindow, status, theme->Text.font, theme->Text.color);

	if (ApiSystem::getInstance()->torrentIsReadyForUpdate())
	{
		Window* window = mWindow;
		addWithLabel(_("START UPDATE FROM TORRENT FILE"), statusText, false, [window]
		{
			window->pushGui(new GuiMsgBox(window, _("REALLY UPDATE FROM TORRENT FILE ?"),
				_("YES"), [window] { new ThreadedUpdater(window, "TORRENT"); },
				_("NO"), nullptr));
		});
	}
	else
		addWithLabel(_("DOWNLOAD STATUS"), statusText);
}
