#include "AnimatedGifPlaylist.h"

AnimatedGifPlaylist::AnimatedGifPlaylist(const std::string& fileName, int frameCount, int delay)
	: mFileName(fileName), mFrameCount(frameCount), mDelay(delay) {}

bool AnimatedGifPlaylist::isCurrentFrame(const std::string& path) const
{
	return mFrameIndex >= 0 && path == currentFramePath();
}

std::string AnimatedGifPlaylist::currentFramePath() const
{
	return mFileName + "," + std::to_string(mFrameIndex);
}

std::string AnimatedGifPlaylist::getNextItem()
{
	if (++mFrameIndex >= mFrameCount)
		mFrameIndex = 0;
	return currentFramePath();
}
