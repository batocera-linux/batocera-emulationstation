#pragma once

#include "LevelInfoComponent.h"

class VolumeInfoComponent : public LevelInfoComponent
{
public:
	VolumeInfoComponent(Window* window, bool actionLine = true);

protected:
	int getLevel() override;
	void onLevelChanged() override;
	void renderBar(unsigned int backColor, unsigned int fillColor) override;
};
