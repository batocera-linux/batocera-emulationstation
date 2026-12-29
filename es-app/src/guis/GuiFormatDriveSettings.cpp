#include "guis/GuiFormatDriveSettings.h"

#include "guis/GuiMsgBox.h"
#include "components/OptionListComponent.h"
#include "ApiSystem.h"
#include "LocaleES.h"
#include "ThreadedBluetooth.h"
#include "Window.h"

GuiFormatDriveSettings::GuiFormatDriveSettings(Window* window)
	: GuiSettings(window, _("FORMAT DEVICE").c_str())
{
	addDriveOption();
	addFileSystemOption();
	addEntry(_("FORMAT NOW"), false, [this] { formatNow(); });
}

void GuiFormatDriveSettings::addDriveOption()
{
	mDrives = std::make_shared<OptionListComponent<std::string>>(mWindow, _("DEVICE TO FORMAT"), false);

	auto disks = ApiSystem::getInstance()->getFormatDiskList();
	if (disks.empty())
		mDrives->add(_("NONE"), "", false);
	else
	{
		for (const auto& disk : disks)
		{
			auto idx = disk.find(' ');
			if (idx != std::string::npos)
				mDrives->add(disk.substr(idx + 1), disk.substr(0, idx), false);
		}
	}

	mDrives->selectFirstItem();
	addWithLabel(_("DEVICE TO FORMAT"), mDrives);
}

void GuiFormatDriveSettings::addFileSystemOption()
{
	mFileSystems = std::make_shared<OptionListComponent<std::string>>(mWindow, _("FILE SYSTEM"), false);

	auto fileSystems = ApiSystem::getInstance()->getFormatFileSystems();
	if (fileSystems.empty())
		mFileSystems->add(_("NONE"), "", false);
	else
	{
		for (const auto& fs : fileSystems)
			mFileSystems->add(fs, fs, false);
	}

	mFileSystems->selectFirstItem();
	addWithLabel(_("FILE SYSTEM"), mFileSystems);
}

void GuiFormatDriveSettings::formatNow()
{
	Window* window = mWindow;

	std::string disk = mDrives->getSelected();
	std::string fs = mFileSystems->getSelected();

	if (disk.empty() || fs.empty())
	{
		window->pushGui(new GuiMsgBox(window, _("SELECTED OPTIONS ARE INVALID")));
		return;
	}

	window->pushGui(new GuiMsgBox(window, _("ARE YOU SURE YOU WANT TO FORMAT THIS DRIVE?"), _("YES"), [this, window, disk, fs]
	{
		ThreadedFormatter::start(window, disk, fs);
		close();
	}, _("NO"), nullptr));
}
