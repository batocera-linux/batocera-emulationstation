#include "GuiDmdSettings.h"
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

GuiDmdSettings::GuiDmdSettings(Window* window) : GuiSettings(window, _("DMD").c_str())
{
	// server
	auto services = ApiSystem::getInstance()->getServices();
	std::string current_server = "";
	for (unsigned int i = 0; i < services.size(); i++) {
		if (services[i].enabled) {
			if (services[i].name == "dmd_real")      current_server = "dmd_real";
			if (services[i].name == "dmd_simulator") current_server = "dmd_simulator";
		}
	}
	auto server = std::make_shared< OptionListComponent<std::string> >(window, _("SERVER"), false);
	server->addRange({ { _("DISABLED"), "" }, { _("DMDSERVER (for real dmd)"), "dmd_real" }, { _("SIMULATOR (for web dmd)"), "dmd_simulator" } }, current_server);
	addWithDescription(_("SERVER"), _("dmd server"), server);

	// format
	auto format = std::make_shared< OptionListComponent<std::string> >(window, _("FORMAT"), false);
	std::string current_format = SystemConf::getInstance()->get("dmd.format");
	format->addRange({ { _("AUTO"), "" }, { "SD", "sd" }, { "HD", "hd" } }, current_format);
	addWithDescription(_("FORMAT"), _("dmd matrix size"), format);

	addGroup("ZEDMD");

	// zedmd.brightness
	auto zedmd_brightness = std::make_shared< OptionListComponent<std::string> >(window, _("BRIGHTNESS"), false);
	std::string current_zedmd_brightness = SystemConf::getInstance()->get("dmd.zedmd.brightness");
	zedmd_brightness->addRange({ { _("AUTO"), "" }, { "0", "0" }, { "1", "1" }, { "2", "2" }, { "3", "3" }, { "4", "4" }, { "5", "5" }, { "6", "6" }, { "7", "7" }, { "8", "8" }, { "9", "9" }, { "10", "10" }, { "11", "11" }, { "12", "12" }, { "13", "13" }, { "14", "14" }, { "15", "15" } }, current_zedmd_brightness);
	addWithLabel(_("BRIGHTNESS"), zedmd_brightness);

	addSaveFunc([window, server, format, zedmd_brightness, current_server, current_format, current_zedmd_brightness] {
		bool needRestart = false;
		bool needSave = false;

		if (current_format != format->getSelected()) {
			SystemConf::getInstance()->set("dmd.format", format->getSelected());
			needSave = true;
		}
		if (current_zedmd_brightness != zedmd_brightness->getSelected()) {
			SystemConf::getInstance()->set("dmd.zedmd.brightness", zedmd_brightness->getSelected());
			needRestart = true;
			needSave = true;
		}

		if (server->getSelected() != current_server) {
			needRestart = true;
		}

		if (needSave) {
			SystemConf::getInstance()->saveSystemConf();
		}

		if (needRestart) {
			bool stopped = false;
			bool started = false;

			// stop the existing server
			if (current_server != "") {
				ApiSystem::getInstance()->enableService(current_server, false);
				stopped = true;
			}
			// start the new server
			if (server->getSelected() != "") {
				ApiSystem::getInstance()->enableService(server->getSelected(), true);
				started = true;
			}

			if (stopped && !started) {
				window->displayNotificationMessage(_U("\uF011  ") + _("DMDSERVER stopped"));
			}
			else if (stopped && started) {
				window->displayNotificationMessage(_U("\uF011  ") + _("DMDSERVER restarted"));
			}
			else if (!stopped && started) {
				window->displayNotificationMessage(_U("\uF011  ") + _("DMDSERVER started"));
			}
		}
		});
}
