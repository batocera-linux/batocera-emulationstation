#include "GifAnimation.h"

#include <climits>
#include <cstring>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_FAILURE_STRINGS
#define STBI_NO_STDIO
#include "utils/stb_image_gif_wrapper.h"

bool GifAnimation::matches(const unsigned char* bytes, size_t length)
{
	return bytes && length >= 6 && (!memcmp(bytes, "GIF87a", 6) || !memcmp(bytes, "GIF89a", 6));
}

// Count the GIF frames and read the first frame delay without decoding any pixels.
bool GifAnimation::readMetadata(const unsigned char* bytes, size_t length, int& frameCount, int& firstFrameDelayMs)
{
	if (!matches(bytes, length) || length < 13)
		return false;
	int parsedFrameCount = 0;
	int parsedFirstFrameDelayMs = 100;
	size_t pos = 13;
	auto skip = [&](size_t n) {
		if (n > length - pos) return false;
		pos += n;
		return true;
	};
	auto skipPalette = [&](unsigned flags) {
		return !(flags & 128) || skip(3u << ((flags & 7) + 1));
	};
	if (!skipPalette(bytes[10])) return false;
	int delay = 100;
	while (pos < length)
	{
		const unsigned tag = bytes[pos++];
		if (tag == 0x3b)
		{
			if (parsedFrameCount == 0) return false;
			frameCount = parsedFrameCount;
			firstFrameDelayMs = parsedFirstFrameDelayMs;
			return true;
		}
		if (tag == 0x2c)
		{
			if (!skip(9) || !skipPalette(bytes[pos - 1]) || !skip(1)) return false;
			if (parsedFrameCount == INT_MAX) return false;
			if (parsedFrameCount++ == 0) parsedFirstFrameDelayMs = delay;
			delay = 100;
		}
		else if (tag == 0x21)
		{
			if (!skip(1)) return false;
			if (bytes[pos - 1] == 0xf9)
			{
				if (!skip(6) || bytes[pos - 6] != 4 || bytes[pos - 1] != 0) return false;
				delay = 10 * (bytes[pos - 4] + 256 * bytes[pos - 3]);
				if (!delay) delay = 100;
				continue;
			}
		}
		else return false;

		while (pos < length && bytes[pos] != 0)
		{
			const unsigned block = bytes[pos++];
			if (!skip(block)) return false;
		}
		if (!skip(1)) return false;
	}
	return false;
}

GifAnimation::GifAnimation(std::shared_ptr<const unsigned char> bytes, int length, Vector2i size)
	: mEncodedData(std::move(bytes)), mDecoder(new StbGifFrameDecoder(mEncodedData.get(), length)), mSize(size) {}

GifAnimation::~GifAnimation() = default;

const unsigned char* GifAnimation::decodeFrame(int index)
{
	return index >= 0 && index < mFrameCount ? mDecoder->decodeFrame(index) : nullptr;
}

std::unique_ptr<GifAnimation> GifAnimation::open(std::shared_ptr<const unsigned char> bytes, size_t length, int requiredFrame)
{
	if (!matches(bytes.get(), length) || length < 13 || length > INT_MAX) return nullptr;
	const int w = bytes.get()[6] + 256 * bytes.get()[7];
	const int h = bytes.get()[8] + 256 * bytes.get()[9];
	if (!w || !h || !stbi__mad3sizes_valid(4, w, h, 0)) return nullptr;
	std::unique_ptr<GifAnimation> gif(new GifAnimation(bytes, static_cast<int>(length), Vector2i(w, h)));
	if (requiredFrame >= 0)
	{
		// We only need one frame here, so skip counting the rest.
		if (requiredFrame == INT_MAX) return nullptr;
		gif->mFrameCount = requiredFrame + 1;
	}
	else if (!readMetadata(bytes.get(), length, gif->mFrameCount, gif->mFirstFrameDelayMs))
		return nullptr;
	return gif;
}
