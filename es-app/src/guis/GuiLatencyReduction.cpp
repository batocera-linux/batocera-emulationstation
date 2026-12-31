#include "GuiLatencyReduction.h"

#include "components/OptionListComponent.h"
#include "GameSettings.h"
#include "LocaleES.h"

GuiLatencyReduction::GuiLatencyReduction(Window* window, const std::string& configName)
	: GuiSettings(window, _("LATENCY REDUCTION").c_str()), mConfigName(configName)
{
	// run-ahead
	auto runahead_enabled = std::make_shared<OptionListComponent<std::string>>(mWindow, _("RUN-AHEAD FRAMES"));
	runahead_enabled->addRange({ { _("AUTO"), "" }, { _("NONE"), "0" }, { "1", "1" }, { "2", "2" }, { "3", "3" }, { "4", "4" }, { "5", "5" }, { "6", "6" } }, GameSettings::getInstance()->get(configName + ".runahead"));
	addWithDescription(_("RUN-AHEAD FRAMES"), _("High numbers can result in visible jitter."), runahead_enabled);
	addSaveFunc([configName, runahead_enabled] { GameSettings::getInstance()->set(configName + ".runahead", runahead_enabled->getSelected()); });

	// second instance
	auto secondinstance = std::make_shared<OptionListComponent<std::string>>(mWindow, _("USE SECOND INSTANCE FOR RUN-AHEAD"));
	secondinstance->addRange({ { _("AUTO"), "" }, { _("ON"), "1" }, { _("OFF"), "0" } }, GameSettings::getInstance()->get(configName + ".secondinstance"));
	addWithDescription(_("USE SECOND INSTANCE FOR RUN-AHEAD"), _("Can prevent audio skips on button presses."), secondinstance);
	addSaveFunc([configName, secondinstance] { GameSettings::getInstance()->set(configName + ".secondinstance", secondinstance->getSelected()); });

	// auto frame delay
	auto video_frame_delay_auto = std::make_shared<OptionListComponent<std::string>>(mWindow, _("AUTOMATIC FRAME DELAY"));
	video_frame_delay_auto->addRange({ { _("AUTO"), "" }, { _("ON"), "1" }, { _("OFF"), "0" } }, GameSettings::getInstance()->get(configName + ".video_frame_delay_auto"));
	addWithDescription(_("AUTO FRAME DELAY"), _("Automatically decrease frame delay temporarily to prevent frame drops. Can introduce stuttering."), video_frame_delay_auto);
	addSaveFunc([configName, video_frame_delay_auto] { GameSettings::getInstance()->set(configName + ".video_frame_delay_auto", video_frame_delay_auto->getSelected()); });

	// variable refresh rate (freesync, gsync, etc.)
	auto vrr_runloop_enable = std::make_shared<OptionListComponent<std::string>>(mWindow, _("VARIABLE REFRESH RATE (G-SYNC, FREESYNC)"));
	vrr_runloop_enable->addRange({ { _("AUTO"), "" }, { _("ON"), "1" }, { _("OFF"), "0" } }, GameSettings::getInstance()->get(configName + ".vrr_runloop_enable"));
	addWithDescription(_("VARIABLE REFRESH RATE"), _("Don't deviate from core requested timing. G-Sync, FreeSync, HDMI 2.1 VRR."), vrr_runloop_enable);
	addSaveFunc([configName, vrr_runloop_enable] { GameSettings::getInstance()->set(configName + ".vrr_runloop_enable", vrr_runloop_enable->getSelected()); });
}
