#pragma once

#include "guis/GuiSettings.h"

class GuiMenu;

class GuiSystemSettings : public GuiSettings
{
public:
	GuiSystemSettings(Window* window, GuiMenu* parentMenu);

private:
	void openServicesSettings();
	void openDeveloperSettings();
	void openRetroachievementsSettings();
	void openNetplaySettings();
	void openMissingBiosSettings();
	void openSystemInformations();
	void openUnmountDriveSettings();
	void openDmdSettings();
	void openMultiScreensSettings();

	void addSystemOptions();
	void addLanguageOption();
	void addKeyboardOptions();
	void addTimezoneOption();
	void addPowerAndAccessibilityOptions();
	void addUIModeOption();
	void addIntegrationOptions();

	void addHardwareOptions();
	void addBrightnessOptions();
	void addBatteryOption();
	void addVideoOutputOptions();
	void addAudioOptions();
	void addScreenOptions();
	void addDeviceOptions();
	void addOverclockOption();

	void addStorageOptions();
	void addStorageDeviceOption();
	void addExternalDiskFormatOption();
	void addAdvancedOptions();

	void openKodiSettings();
	void openSecuritySettings();
	void applyChanges();

	GuiMenu* mParentMenu;
};
