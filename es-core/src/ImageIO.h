#pragma once
#ifndef ES_CORE_IMAGE_IO
#define ES_CORE_IMAGE_IO

#include <stdlib.h>
#include <vector>
#include <string>
#include <memory>
#include <cstdlib>
#include "math/Vector2f.h"
#include "math/Vector2i.h"


class MaxSizeInfo
{
public:
	static const MaxSizeInfo Empty;

	MaxSizeInfo(float x, float y) : mSize(Vector2f(x, y)), mExternalZoom(false), mExternalZoomKnown(false) { }
	MaxSizeInfo(Vector2f size) : mSize(size), mExternalZoom(false), mExternalZoomKnown(false) { }

	MaxSizeInfo(float x, float y, bool externalZoom) : mSize(Vector2f(x, y)), mExternalZoom(externalZoom), mExternalZoomKnown(true) { }
	MaxSizeInfo(Vector2f size, bool externalZoom) : mSize(size), mExternalZoom(externalZoom), mExternalZoomKnown(true) { }

	const bool empty() const { return mSize.x() <= 1 && mSize.y() <= 1; }

	const float x() const { return mSize.x(); }
	const float y() const { return mSize.y(); }
	const Vector2f& size() const { return mSize; }

	const bool externalZoom() const { return mExternalZoom; }
	const bool isExternalZoomKnown() const { return mExternalZoomKnown; }

private:
	MaxSizeInfo() : mSize(Vector2f(0, 0)), mExternalZoom(false), mExternalZoomKnown(false) { }

	Vector2f mSize;
	bool	 mExternalZoom;
	bool	 mExternalZoomKnown;
};


// Owned RGBA pixels, with the top scanline first. stb and tiny_webp use malloc.
struct ImagePixelDeleter
{
	void operator()(unsigned char* pixels) const { std::free(pixels); }
};
using ImagePixels = std::unique_ptr<unsigned char, ImagePixelDeleter>;

inline ImagePixels allocateImagePixels(size_t bytes)
{
	return ImagePixels(static_cast<unsigned char*>(std::malloc(bytes)));
}

// Each instance retains its position for sequential frame decoding. Currently supports GIF.
class AnimatedImage
{
public:
	static std::unique_ptr<AnimatedImage> open(std::shared_ptr<const unsigned char> bytes, size_t length);
	~AnimatedImage();
	int frameCount() const;
	int frameDelay() const;
	Vector2i sourceSize() const;
	ImagePixels renderFrame(int index, MaxSizeInfo* maxSize, size_t& width, size_t& height,
		Vector2i* baseSize, Vector2i* packedSize);
	bool render(int index, Vector2i target, unsigned char* output);

private:
	friend class ImageIO;
	static std::unique_ptr<AnimatedImage> open(std::shared_ptr<const unsigned char> bytes, size_t length, int requiredFrame);
	struct State;
	explicit AnimatedImage(std::unique_ptr<State> state);
	std::unique_ptr<State> mState;
};

class ImageIO
{
public:
	static ImagePixels loadFromMemoryRGBA32(const unsigned char * data, const size_t size, size_t & width, size_t & height, MaxSizeInfo* maxSize = nullptr, Vector2i* baseSize = nullptr, Vector2i* packedSize = nullptr, int subImageIndex = -1);
	static bool resizeForScraper(const unsigned char* data, int length, int& width, int& height, std::vector<unsigned char>& output);
	
	static Vector2f getPictureMinSize(Vector2f imageSize, Vector2f maxSize);
	
	static Vector2i adjustPictureSize(Vector2i imageSize, Vector2i maxSize, bool externSize = false);	
	static Vector2f adjustPictureSizeF(float cxDIB, float cyDIB, float iMaxX, float iMaxY, bool externSize = false);
	static Vector2f adjustPictureSizeF(Vector2f imageSize, Vector2f maxSize, bool externSize = false);

	static bool		getMultiBitmapInformation(const std::string& path, int& totalFrames, int& frameTime);

	static Vector2i getRasterOutputSize(const Vector2i& sourceSize, const MaxSizeInfo* maxSize, const Vector2i& screenSize);
};

#endif // ES_CORE_IMAGE_IO
