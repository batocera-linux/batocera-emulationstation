#include "VolumeInfoComponent.h"
#include "components/TextComponent.h"
#include "LocaleES.h"
#include "VolumeControl.h"
#include "Window.h"

#define PADDING_PX			(Renderer::getScreenWidth()*0.006)
#define PADDING_BAR			(Renderer::isSmallScreen() ? Renderer::getScreenWidth()*0.02 : Renderer::getScreenWidth()*0.006)

VolumeInfoComponent::VolumeInfoComponent(Window* window, bool actionLine)
	: LevelInfoComponent(window)
{
	auto font = mLabel->getFont();

	Vector2f fullSize(
		2 * PADDING_PX + font->sizeText("100%").x(),
		2 * PADDING_PX + Renderer::getScreenHeight() * 0.20f);
	
	fullSize.y() = fullSize.x() * 2.5f;

	float iconHeight = mIcon->getFont()->sizeText(_U("")).y();
	fullSize.y() += iconHeight;

	setSize(fullSize);

	int h = font->sizeText("100%").y() + PADDING_PX;

	mIcon->setPosition(0, fullSize.y() - h - iconHeight);
	mIcon->setSize(fullSize.x(), iconHeight);

	mLabel->setPosition(0, fullSize.y() - h);
	mLabel->setSize(fullSize.x(), h);

	// FCA TopLeft
	float posX = Renderer::getScreenWidth() * 0.02f;
	float posY = Renderer::getScreenHeight() * 0.04f;

	setPosition(posX, posY, 0);
}

int VolumeInfoComponent::getLevel()
{
	return VolumeControl::getInstance()->getVolume();
}

void VolumeInfoComponent::onLevelChanged()
{
	mIcon->setText(mLevel == 0 ? _U("") : _U(""));

	if (mLevel == 0)
		mLabel->setText("X");
	else
		mLabel->setText(std::to_string(mLevel) + "%");
}

void VolumeInfoComponent::renderBar(unsigned int backColor, unsigned int fillColor)
{
	float x = PADDING_PX + PADDING_BAR;
	float y = PADDING_PX * 2;
	float w = getSize().x() - 2 * PADDING_PX - 2 * PADDING_BAR;
	float h = mIcon->getPosition().y() - y;
	
	Renderer::drawRect(x, y, w, h, backColor);

	float px = (h*mLevel) / 100;
	Renderer::drawRect(x, y + h - px, w, px, fillColor);
}
