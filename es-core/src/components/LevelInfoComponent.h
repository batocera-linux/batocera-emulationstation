#pragma once

#include "GuiComponent.h"

class NinePatchComponent;
class TextComponent;
class Window;

// A popup that shows a polled level for a few seconds after it changes
class LevelInfoComponent : public GuiComponent
{
public:
	LevelInfoComponent(Window* window);
	virtual ~LevelInfoComponent();

	void render(const Transform4x4f& parentTrans) override;
	void update(int deltaTime) override;
	void onSizeChanged() override;

	void reset() { mLevel = -1; }

protected:
	// the level in percent, -1 when there is none to show
	virtual int getLevel() = 0;
	virtual void onLevelChanged() {}
	virtual void renderBar(unsigned int backColor, unsigned int fillColor) = 0;

	NinePatchComponent* mFrame;
	TextComponent*		mIcon;
	TextComponent*		mLabel;

	int mLevel;

private:
	void hide();

	int mCheckTime;
	int mDisplayTime;
};
