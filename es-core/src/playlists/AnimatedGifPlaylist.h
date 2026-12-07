#include "components/ImageComponent.h"

class AnimatedGifPlaylist : public IPlaylist
{
public:
	AnimatedGifPlaylist(const std::string& fileName, int totalFrames, int delay, bool gifPlayback = false);

	const std::string& fileName() const { return mFileName; }
	bool usesGifDecoder() const { return mGifPlayback; }
	int currentIndex() const { return (mCurrentIndex + mTotalFrames - 1) % mTotalFrames; }

	std::string getNextItem() override;
	int getDelay() override;
	bool getRotateOnShow() override;

private:
	std::string mFileName;
	int  mTotalFrames;
	bool mGifPlayback = false;
	int  mDelay;

	int  mCurrentIndex;
};
