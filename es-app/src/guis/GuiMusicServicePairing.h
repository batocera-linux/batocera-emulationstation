#pragma once
#ifndef ES_APP_GUIS_GUI_MUSIC_SERVICE_PAIRING_H
#define ES_APP_GUIS_GUI_MUSIC_SERVICE_PAIRING_H

#include "GuiComponent.h"
#include "components/ComponentGrid.h"
#include "components/NinePatchComponent.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <memory>
#include <vector>

class TextComponent;
class ButtonComponent;
class QrCodeComponent;
class MusicService;

// Code login of a streaming music service : shows the approval link as a QR code plus the
// code, and waits for the service to report a linked account.
class GuiMusicServicePairing : public GuiComponent
{
public:
	GuiMusicServicePairing(Window* window, MusicService* service, const std::function<void(bool linked)>& onClose);
	~GuiMusicServicePairing();

	bool input(InputConfig* config, Input input) override;
	void update(int deltaTime) override;
	void onSizeChanged() override;
	std::vector<HelpPrompt> getHelpPrompts() override;

private:
	enum class Phase { STARTING, WAITING, LINKED, FAILED };

	void threadPairing();
	void startPairing();
	void setPhase(Phase phase, const std::string& error = "");
	void setButtons(bool askFields);
	void askField(size_t index, std::vector<std::pair<std::string, std::string>> values);
	void closeGui();

	NinePatchComponent mBackground;
	ComponentGrid mGrid;
	std::shared_ptr<TextComponent> mTitle;
	std::shared_ptr<QrCodeComponent> mQrCode;
	std::shared_ptr<TextComponent> mMessage;
	std::shared_ptr<ComponentGrid> mButtonGrid;

	MusicService* mService;
	std::function<void(bool)> mOnClose;

	std::thread mThread;
	std::atomic<bool> mCancel;

	std::mutex mMutex;
	Phase mPhase;
	Phase mShownPhase;
	std::string mError;
	std::string mUrl;
	std::string mCode;
	std::vector<std::string> mFields;
	bool mClosing;
};

#endif
