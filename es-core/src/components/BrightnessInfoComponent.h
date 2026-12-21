#pragma once

#include "LevelInfoComponent.h"

class BrightnessInfoComponent : public LevelInfoComponent
{
public:
	BrightnessInfoComponent(Window* window);

protected:
	int getLevel() override;
	void onLevelChanged() override;
	void renderBar(unsigned int backColor, unsigned int fillColor) override;

private:
	std::string mPath;
	int mMaxBrightness;
};
