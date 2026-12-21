#include "BrightnessInfoComponent.h"
#include "components/TextComponent.h"
#include "LocaleES.h"
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"
#include "Window.h"

#define PADDING_PX			(Renderer::getScreenWidth()*0.006)
#define PADDING_BAR			(Renderer::isSmallScreen() ? Renderer::getScreenWidth()*0.02 : Renderer::getScreenWidth()*0.006)

BrightnessInfoComponent::BrightnessInfoComponent(Window* window)
	: LevelInfoComponent(window)
{
	mMaxBrightness = 0;

#if !WIN32
	// the first backlight, in the order batocera-brightness and the brightness menu use
	auto backlights = Utils::FileSystem::getDirContent("/sys/class/backlight");
	backlights.sort();

	for (auto backlight : backlights)
	{
		int max = Utils::String::toInteger(Utils::FileSystem::readAllText(backlight + "/max_brightness"));
		if (max > 0)
		{
			mPath = backlight + "/brightness";
			mMaxBrightness = max;
			break;
		}
	}
#endif

	Vector2f labelSize = mLabel->getFont()->sizeText("100%");

	// as thick as the volume bar
	float thickness = labelSize.x() - 2 * PADDING_BAR;
	labelSize.x() += 2 * PADDING_PX;

	Vector2f fullSize(
		Renderer::getScreenWidth() * (Renderer::isSmallScreen() ? 0.42f : 0.24f),
		thickness + 4 * PADDING_PX);

	setSize(fullSize);

	mIcon->setText(_U(""));
	mIcon->setPosition(PADDING_PX * 3, 0);
	mIcon->setSize(mIcon->getFont()->sizeText(mIcon->getText()).x(), fullSize.y());

	mLabel->setPosition(fullSize.x() - labelSize.x() - PADDING_PX, 0);
	mLabel->setSize(labelSize.x(), fullSize.y());

	setScaleOrigin(Vector2f(0.5f, 0.0f));
	setPosition((Renderer::getScreenWidth() - fullSize.x()) / 2.0f, Renderer::getScreenHeight() * 0.04f, 0);
}

int BrightnessInfoComponent::getLevel()
{
	if (mPath.empty())
		return -1;

	// a backlight at 0 is a screen turned off, as in suspend, not a level to show
	int value = Utils::String::toInteger(Utils::FileSystem::readAllText(mPath));
	if (value <= 0)
		return -1;

	return (value * 100 + mMaxBrightness / 2) / mMaxBrightness;
}

void BrightnessInfoComponent::onLevelChanged()
{
	mLabel->setText(std::to_string(mLevel) + "%");
}

void BrightnessInfoComponent::renderBar(unsigned int backColor, unsigned int fillColor)
{
	float x = mIcon->getPosition().x() + mIcon->getSize().x() + PADDING_PX * 2;
	float h = getSize().y() - 4 * PADDING_PX;
	float y = (getSize().y() - h) / 2.0f;
	float w = mLabel->getPosition().x() - x;

	Renderer::drawRect(x, y, w, h, backColor);
	Renderer::drawRect(x, y, (w * mLevel) / 100, h, fillColor);
}
