#pragma once

#include "GuiSettings.h"
#include "SystemData.h"
#include "utils/VectorEx.h"

class Window;

class GuiGamesSettings : public GuiSettings
{
public:
	GuiGamesSettings(Window* window);
	~GuiGamesSettings();

	static void popSystemConfigurationGui(Window* mWindow, SystemData* systemData);
	static void popGameConfigurationGui(Window* mWindow, FileData* fileData);

	static void editKeyboardMappings(Window* window, IKeyboardMapContainer* mapping, bool editable);

private:
	enum class Page { SETTINGS, FEATURES, RETROACHIEVEMENTS, NETPLAY };

	void loadActivePage();
	void addSettingsOptions();
	void addCommonFeaturesOptions();
	void addControllerFeaturesOptions();
	void addFeaturesOptions();	
	void addRetroachievementsOptions();
	void addNetplayOptions();
	void addRelayServerOptions();

	void openMissingBiosSettings();

	static void popSpecificConfigurationGui(Window* mWindow, std::string title, std::string configName, SystemData* systemData, FileData* fileData, bool selectCoreLine = false);

	static void openLatencyReductionConfiguration(Window* mWindow, std::string configName);
	static bool hasGlobalFeature(const std::string& name);

	static void addFeatureItem(Window* window, GuiSettings* settings, const CustomFeature& feat, const std::string& configName, const std::string& system, const std::string& emulator, const std::string& core);
	static void addFeatures(const VectorEx<CustomFeature>& features, Window* window, GuiSettings* settings, const std::string& configName, const std::string& system, const std::string& emulator, const std::string& core, const std::string& defaultGroupName = "", bool addDefaultGroupOnlyIfNotFirst = false);

	static void addDecorationSetOptionListComponent(Window* window, GuiSettings* parentWindow, const std::vector<DecorationSetInfo>& sets, const std::string& configName = "global");
	static void createDecorationItemTemplate(Window* window, std::vector<DecorationSetInfo> sets, std::string data, ComponentListRow& row);

	static std::string getFeatureMenuDescription(const std::string& configName, const VectorEx<CustomFeature>& items);

	std::vector<Page> mPages;
	bool mSelectRelayServer = false;
};
