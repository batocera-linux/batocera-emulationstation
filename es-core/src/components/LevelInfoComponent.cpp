#include "LevelInfoComponent.h"
#include "ThemeData.h"
#include "PowerSaver.h"
#include "components/NinePatchComponent.h"
#include "components/TextComponent.h"
#include "Window.h"

#define VISIBLE_TIME		2650
#define FADE_TIME			250
#define CHECKLEVELDELAY		40

LevelInfoComponent::LevelInfoComponent(Window* window)
	: GuiComponent(window)
{
	mDisplayTime = -1;
	mLevel = -1;
	mCheckTime = 0;

	auto theme = ThemeData::getMenuTheme();

	auto font = theme->TextSmall.font;
	if (Renderer::isSmallScreen())
		font = theme->Text.font;

	mFrame = new NinePatchComponent(window);
	mFrame->setImagePath(theme->Background.path);
	mFrame->setEdgeColor(theme->Background.color);
	mFrame->setCenterColor(theme->Background.centerColor);
	mFrame->setCornerSize(theme->Background.cornerSize);
	mFrame->setPostProcessShader(theme->Background.menuShader, false);
	addChild(mFrame);

	// the glyph is drawn small for its font size
	auto iconFont = Font::get((int)(font->getSize() * 1.3f), font->getPath());

	mIcon = new TextComponent(mWindow, "", iconFont, theme->Text.color, ALIGN_CENTER);
	addChild(mIcon);

	mLabel = new TextComponent(mWindow, "", font, theme->Text.color, ALIGN_CENTER);
	addChild(mLabel);
}

LevelInfoComponent::~LevelInfoComponent()
{
	delete mLabel;
	delete mIcon;
	delete mFrame;
}

void LevelInfoComponent::onSizeChanged()
{
	GuiComponent::onSizeChanged();
	mFrame->fitTo(mSize, Vector3f::Zero(), Vector2f(-32, -32));
}

void LevelInfoComponent::hide()
{
	mDisplayTime = -1;

	if (isVisible())
	{
		setVisible(false);
		PowerSaver::resume();
	}
}

void LevelInfoComponent::update(int deltaTime)
{
	GuiComponent::update(deltaTime);

	if (mDisplayTime >= 0)
	{
		mDisplayTime += deltaTime;
		if (mDisplayTime > VISIBLE_TIME + FADE_TIME)
			hide();
	}

	mCheckTime += deltaTime;
	if (mCheckTime < CHECKLEVELDELAY)
		return;

	mCheckTime = 0;

	int level = getLevel();
	if (level == mLevel)
		return;

	bool firstTime = (mLevel < 0);

	mLevel = level;

	if (mLevel < 0)
	{
		hide();
		return;
	}

	onLevelChanged();

	if (!firstTime)
	{
		mDisplayTime = 0;

		if (!isVisible())
		{
			setVisible(true);
			PowerSaver::pause();
		}
	}
}

void LevelInfoComponent::render(const Transform4x4f& parentTrans)
{
	if (!mVisible || mDisplayTime < 0)
		return;

	auto theme = ThemeData::getMenuTheme();

	int opacity = 255 - Math::max(0, (mDisplayTime - VISIBLE_TIME) * 255 / FADE_TIME);
	setOpacity(opacity);
	setScale(opacity / 255.0f);

	GuiComponent::render(parentTrans);

	Transform4x4f trans = parentTrans * getTransform();
	Renderer::setMatrix(trans);

	renderBar((theme->Text.color & 0xFFFFFF00) | (opacity / 2), (theme->TextSmall.color & 0xFFFFFF00) | opacity);
}
