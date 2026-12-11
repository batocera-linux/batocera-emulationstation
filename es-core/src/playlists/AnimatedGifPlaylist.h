#pragma once

#include "components/ImageComponent.h"

class AnimatedGifPlaylist : public IPlaylist
{
public:
	AnimatedGifPlaylist(const std::string& fileName, int frameCount, int delay);

	bool isCurrentFrame(const std::string& path) const;
	std::string getNextItem() override;
	int getDelay() override { return mDelay; }

private:
	std::string currentFramePath() const;

	std::string mFileName;
	int mFrameCount;
	int mDelay;
	int mFrameIndex = -1;
};
