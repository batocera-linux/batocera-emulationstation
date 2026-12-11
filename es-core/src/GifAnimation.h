#pragma once

#include "math/Vector2i.h"
#include <cstddef>
#include <memory>

class StbGifFrameDecoder;

class GifAnimation
{
public:
	static bool matches(const unsigned char* bytes, size_t length);
	static bool readMetadata(const unsigned char* bytes, size_t length, int& frameCount, int& firstFrameDelayMs);
	static std::unique_ptr<GifAnimation> open(std::shared_ptr<const unsigned char> bytes, size_t length, int requiredFrame);
	~GifAnimation();

	int frameCount() const { return mFrameCount; }
	int frameDelay() const { return mFirstFrameDelayMs; }
	Vector2i sourceSize() const { return mSize; }
	// Native-size RGBA pixels owned by the decoder, valid until the next frame request.
	const unsigned char* decodeFrame(int index);

private:
	GifAnimation(std::shared_ptr<const unsigned char> bytes, int length, Vector2i size);
	std::shared_ptr<const unsigned char> mEncodedData;
	std::unique_ptr<StbGifFrameDecoder> mDecoder;
	Vector2i mSize;
	int mFrameCount = 0;
	int mFirstFrameDelayMs = 100;
};
