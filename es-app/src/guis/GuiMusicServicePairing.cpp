#include "guis/GuiMusicServicePairing.h"

#include "streaming/MusicService.h"
#include "components/ButtonComponent.h"
#include "components/MenuComponent.h"
#include "components/QrCodeComponent.h"
#include "components/TextComponent.h"
#include "guis/GuiTextEditPopup.h"
#include "guis/GuiTextEditPopupKeyboard.h"
#include "Settings.h"
#include "InputConfig.h"
#include "LocaleES.h"
#include "ThemeData.h"
#include "Window.h"
#include "renderers/Renderer.h"
#include "utils/StringUtil.h"

#include <chrono>
#include <vector>

GuiMusicServicePairing::GuiMusicServicePairing(Window* window, MusicService* service, const std::function<void(bool)>& onClose)
	: GuiComponent(window), mBackground(window, ":/frame.png"), mGrid(window, Vector2i(1, 4)),
	mService(service), mOnClose(onClose), mCancel(false), mPhase(Phase::STARTING), mShownPhase(Phase::STARTING), mClosing(false)
{
	auto theme = ThemeData::getMenuTheme();

	mBackground.setImagePath(theme->Background.path);
	mBackground.setEdgeColor(theme->Background.color);
	mBackground.setCenterColor(theme->Background.centerColor);
	mBackground.setCornerSize(theme->Background.cornerSize);

	mTitle = std::make_shared<TextComponent>(mWindow, Utils::String::format(_("LINK %s ACCOUNT").c_str(), Utils::String::toUpper(service->getName()).c_str()), theme->Title.font, theme->Title.color, ALIGN_CENTER);
	mGrid.setEntry(mTitle, Vector2i(0, 0), false, true);

	mQrCode = std::make_shared<QrCodeComponent>(mWindow);
	mGrid.setEntry(mQrCode, Vector2i(0, 1), false, true);

	mMessage = std::make_shared<TextComponent>(mWindow, _("STARTING THE SERVICE..."), theme->Text.font, theme->Text.color, ALIGN_CENTER);
	mGrid.setEntry(mMessage, Vector2i(0, 2), false, true);

	setButtons(false);

	float width = Renderer::getScreenWidth() * (Renderer::isSmallScreen() ? 0.95f : 0.6f);
	float height = Renderer::getScreenHeight() * (Renderer::isSmallScreen() ? 0.95f : 0.85f);
	setSize(width, height);
	setPosition((Renderer::getScreenWidth() - mSize.x()) / 2.0f, (Renderer::getScreenHeight() - mSize.y()) / 2.0f);

	addChild(&mBackground);
	addChild(&mGrid);

	startPairing();
}

void GuiMusicServicePairing::startPairing()
{
	if (mThread.joinable())
		mThread.join();

	{
		std::unique_lock<std::mutex> lock(mMutex);
		mPhase = Phase::STARTING;
		mShownPhase = Phase::STARTING;
		mUrl.clear();
		mFields.clear();
	}

	mQrCode->setText("");
	mMessage->setText(_("STARTING THE SERVICE..."));
	mThread = std::thread(&GuiMusicServicePairing::threadPairing, this);
}

void GuiMusicServicePairing::setButtons(bool askFields)
{
	std::vector<std::shared_ptr<ButtonComponent>> buttons;
	if (askFields)
		buttons.push_back(std::make_shared<ButtonComponent>(mWindow, _("ENTER DETAILS"), _("ENTER DETAILS"), [this]
		{
			askField(0, std::vector<std::pair<std::string, std::string>>());
		}));

	buttons.push_back(std::make_shared<ButtonComponent>(mWindow, _("CANCEL"), _("CANCEL"), [this] { closeGui(); }));

	if (mButtonGrid)
		mGrid.removeEntry(mButtonGrid);

	mButtonGrid = makeButtonGrid(mWindow, buttons);
	mGrid.setEntry(mButtonGrid, Vector2i(0, 3), true, false, Vector2i(1, 1), GridFlags::BORDER_TOP);

	if (mSize.x() > 0)
		onSizeChanged();

	if (askFields)
		mGrid.setCursorTo(Vector2i(0, 3));
}

// Asks the backend's missing values one after the other, then pairs again with them
void GuiMusicServicePairing::askField(size_t index, std::vector<std::pair<std::string, std::string>> values)
{
	if (index >= mFields.size())
	{
		mService->setPairingFields(values);
		setButtons(false);
		startPairing();
		return;
	}

	std::string field = mFields[index];
	std::string title = Utils::String::toUpper(Utils::String::replace(field, "_", " "));

	auto onSave = [this, index, values, field](const std::string& value) mutable
	{
		if (value.empty())
			return;

		values.push_back(std::make_pair(field, value));
		askField(index + 1, values);
	};

	if (Settings::getInstance()->getBool("UseOSK"))
		mWindow->pushGui(new GuiTextEditPopupKeyboard(mWindow, title, "", onSave, false));
	else
		mWindow->pushGui(new GuiTextEditPopup(mWindow, title, "", onSave, false));
}

GuiMusicServicePairing::~GuiMusicServicePairing()
{
	mCancel = true;

	if (mThread.joinable())
		mThread.join();
}

void GuiMusicServicePairing::onSizeChanged()
{
	GuiComponent::onSizeChanged();

	mGrid.setSize(mSize);

	float titleHeight = mTitle->getFont()->getHeight() * 1.5f;
	float messageHeight = mMessage->getFont()->getHeight() * 4.4f;
	float buttonsHeight = mButtonGrid->getSize().y();

	mGrid.setRowHeightPerc(0, titleHeight / mSize.y(), false);
	mGrid.setRowHeightPerc(2, messageHeight / mSize.y(), false);
	mGrid.setRowHeightPerc(3, buttonsHeight / mSize.y(), false);
	mGrid.onSizeChanged();

	mBackground.fitTo(mSize, Vector3f::Zero(), Vector2f(-32, -32));
}

void GuiMusicServicePairing::setPhase(Phase phase, const std::string& error)
{
	std::unique_lock<std::mutex> lock(mMutex);
	mPhase = phase;
	mError = error;
}

void GuiMusicServicePairing::threadPairing()
{
	mService->activate();

	// The daemon needs some seconds to get a code, then renews it when it expires
	auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);

	while (!mCancel)
	{
		if (mService->isLinked())
		{
			setPhase(Phase::LINKED);
			return;
		}

		MusicService::Pairing pairing;
		if (mService->getPairing(pairing) && !pairing.error.empty())
		{
			std::unique_lock<std::mutex> lock(mMutex);
			mFields = pairing.fields;
			mPhase = Phase::FAILED;
			mError = pairing.error;
			return;
		}

		if (!pairing.url.empty())
		{
			std::unique_lock<std::mutex> lock(mMutex);
			if (pairing.url != mUrl)
			{
				mUrl = pairing.url;
				mCode = pairing.code;
				mPhase = Phase::WAITING;
				mShownPhase = Phase::STARTING;
			}
		}
		else if (mUrl.empty() && std::chrono::steady_clock::now() > deadline)
		{
			setPhase(Phase::FAILED, _("THE SERVICE DID NOT ANSWER"));
			return;
		}

		for (int i = 0; i < 10 && !mCancel; i++)
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}
}

void GuiMusicServicePairing::update(int deltaTime)
{
	GuiComponent::update(deltaTime);

	Phase phase;
	std::string error, url, code;
	bool hasFields;
	{
		std::unique_lock<std::mutex> lock(mMutex);
		if (mPhase == mShownPhase)
			return;

		mShownPhase = mPhase;
		phase = mPhase;
		error = mError;
		url = mUrl;
		code = mCode;
		hasFields = !mFields.empty();
	}

	switch (phase)
	{
	case Phase::WAITING:
		mQrCode->setText(url);
		mMessage->setText(
			_("SCAN THE CODE WITH YOUR PHONE, OR OPEN") + "\n" + url + "\n" +
			(code.empty() ? "" : _("AND ENTER THE CODE") + " " + code + "\n") +
			_("WAITING FOR APPROVAL..."));
		break;

	case Phase::LINKED:
	{
		Window* window = mWindow;
		auto onClose = mOnClose;
		delete this;

		window->displayNotificationMessage(_("ACCOUNT LINKED"));
		if (onClose)
			onClose(true);

		return;
	}

	case Phase::FAILED:
		mQrCode->setText("");
		mMessage->setText(_("LINKING FAILED") + "\n" + error);
		if (hasFields)
			setButtons(true);
		break;

	default:
		break;
	}
}

void GuiMusicServicePairing::closeGui()
{
	if (mClosing)
		return;

	mClosing = true;

	auto onClose = mOnClose;
	delete this;

	if (onClose)
		onClose(false);
}

bool GuiMusicServicePairing::input(InputConfig* config, Input input)
{
	if (config->isMappedTo(BUTTON_BACK, input) && input.value != 0)
	{
		closeGui();
		return true;
	}

	return GuiComponent::input(config, input);
}

std::vector<HelpPrompt> GuiMusicServicePairing::getHelpPrompts()
{
	return mGrid.getHelpPrompts();
}
