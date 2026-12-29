#include "GuiUnmountDriveSettings.h"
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

GuiUnmountDriveSettings::GuiUnmountDriveSettings(Window* window) : GuiSettings(window, _("SAFELY EJECT A DISK").c_str())
{
	auto theme = ThemeData::getMenuTheme();
	std::shared_ptr<Font> font = theme->Text.font;
	unsigned int color = theme->Text.color;

	auto s = this;
	auto optionsStorage = std::make_shared<OptionListComponent<std::string>>(window, _("MERGED DRIVE"), false);

	// Ask the manager for a list of merged drives that can be ejected
	std::vector<std::string> merged_drives = ApiSystem::getInstance()->getEjectableDrives();

	bool found = false;
	for (const auto& line : merged_drives)
	{
		size_t delimiter = line.find(":");
		if (delimiter != std::string::npos)
		{
			std::string name = line.substr(0, delimiter);
			std::string path = line.substr(delimiter + 1);
			optionsStorage->add(name, path, false);
			found = true;
}
	}

	if (!found) {
		optionsStorage->add(_("NO MERGED DRIVES FOUND"), "", true);
	}
	else {
		optionsStorage->selectFirstItem();
	}

	addWithLabel(_("MERGED DRIVE"), optionsStorage);

	addEntry(_("EJECT"), false, [s, optionsStorage, window]
		{
			std::string path = optionsStorage->getSelected();
			if (path.empty()) {
				window->pushGui(new GuiMsgBox(window, _("NO DRIVE SELECTED")));
				return;
			}

			window->pushGui(new GuiMsgBox(window, "ARE YOU SURE YOU WANT TO EJECT THIS DRIVE?\n\nThis will unmount the drive and remove it from the boot configuration.",
				"YES, EJECT", [s, window, path]
				{
					auto* ac = window->createAsyncNotificationComponent();
					ac->updateText(_("Ejecting..."));

					window->postToUiThread([window, ac, path, s]() {
						bool success = ApiSystem::getInstance()->ejectDrive(path);

						window->postToUiThread([window, ac, success, s]() {
							ac->close();

							if (success) {
								window->pushGui(new GuiMsgBox(window, "DEVICE EJECTED SAFELY.\nGAME LISTS WILL REFRESH WHEN YOU CLICK OK.", "OK", [window, s] {
									s->close();
									if (ViewController::get()) {
										if (ThreadedScraper::isRunning() || ThreadedHasher::isRunning()) {
											return;
										}
										Scripting::fireEvent("update-gamelists");
										ViewController::reloadAllGames(window, true, true);
									}
									}));
							}
							else {
								window->pushGui(new GuiMsgBox(window, "FAILED TO EJECT DEVICE.", "OK"));
							}
							});
						});
				}, "NO", nullptr));
		});

	mWindow->pushGui(s);
}
