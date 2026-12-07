#include "ImageIO.h"

#include "Log.h"
#include <climits>
#include <string.h>
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"
#include "renderers/Renderer.h"
#include "resources/ResourceManager.h"
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>

#define twp_STATIC
#define twp_IMPLEMENTATION
#include "utils/tiny_webp.h"

#define STB_IMAGE_RESIZE_STATIC
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include "utils/stb_image_resize2.h"

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_FAILURE_STRINGS
#define STBI_NO_STDIO
#include "utils/stb_image.h"

const MaxSizeInfo MaxSizeInfo::Empty;

Vector2i ImageIO::getRasterOutputSize(
	const Vector2i& sourceSize, const MaxSizeInfo* maxSize, const Vector2i& screenSize)
{
	if (maxSize == nullptr)
		return sourceSize;

	const int maxX = (int)Math::round(maxSize->x());
	const int maxY = (int)Math::round(maxSize->y());

	if (maxX <= 0 || maxY <= 0 || (sourceSize.x() <= maxX && sourceSize.y() <= maxY))
	{
		return sourceSize;
	}

	Vector2i output = adjustPictureSize(sourceSize, Vector2i(maxX, maxY), maxSize->externalZoom());

	if (output.x() > screenSize.x() || output.y() > screenSize.y())
		output = adjustPictureSize(output, screenSize, false);

	return output;
}

namespace
{
	uint32_t readPngUint32(const unsigned char* p)
	{
		return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
			(uint32_t(p[2]) << 8) | p[3];
	}

	// The gamma tag comes before the palette and image data.
	uint32_t pngGamma(const unsigned char* data, size_t size)
	{
		for (size_t pos = 8; size - pos >= 12; )
		{
			const auto length = readPngUint32(data + pos);
			const auto type = data + pos + 4;
			if (length > size - pos - 12 || !memcmp(type, "IDAT", 4) || !memcmp(type, "PLTE", 4))
				break;
			if (!memcmp(type, "gAMA", 4) && length == 4)
				return readPngUint32(type + 4);
			pos += length + 12;
		}
		return 0;
	}

	void applyGamma(unsigned char* pixels,
		size_t count, const unsigned char* table)
	{
		for (size_t i = 0; i < count; ++i, pixels += 4)
		{
			pixels[0] = table[pixels[0]];
			pixels[1] = table[pixels[1]];
			pixels[2] = table[pixels[2]];
		}
	}

	bool isWebPImage(const unsigned char* data, size_t size)
	{
		return size >= 12 && !memcmp(data, "RIFF", 4) && !memcmp(data + 8, "WEBP", 4);
	}

	unsigned char* decodeStbRGBA(const unsigned char* data, int size, int& sourceWidth, int& sourceHeight,
		bool& correctGamma, unsigned char (&gammaTable)[256])
	{
		const bool isPng =
			size >= 8 &&
			data[0] == 0x89 && data[1] == 'P' &&
			data[2] == 'N' && data[3] == 'G' &&
			data[4] == 0x0D && data[5] == 0x0A &&
			data[6] == 0x1A && data[7] == 0x0A;

		const auto gamma = isPng ? pngGamma(data, size) : 0;
		const double displayGamma = 2.2 * gamma / 100000.0;
		// Use the same rounding and cutoff as libpng.
		const double exponent = gamma ? std::round(100000.0 / displayGamma) / 100000.0 : 1.0;
		correctGamma = gamma && (displayGamma < 0.95 || exponent < 0.95);
		const bool wideGamma = correctGamma && size > 24 && data[24] == 16;
		if (correctGamma && !wideGamma)
		{
			for (int i = 0; i < 256; ++i)
				gammaTable[i] = static_cast<unsigned char>(std::lround(255 * std::pow(i / 255.0, exponent)));
		}

		int channels = 0;

		if (wideGamma)
		{
			std::unique_ptr<stbi_us, decltype(&stbi_image_free)> wide(
				stbi_load_16_from_memory(data, static_cast<int>(size), &sourceWidth, &sourceHeight,
					&channels, 4), stbi_image_free);
			if (!wide) return nullptr;
			// Apply the transfer curve before reducing 16-bit channels to eight bits.
			const size_t count = size_t(sourceWidth) * sourceHeight * 4;
			auto reduced = reinterpret_cast<unsigned char*>(wide.get());
			for (size_t i = 0; i < count; ++i)
				reduced[i] = (i % 4 == 3) ? wide.get()[i] >> 8 : static_cast<unsigned char>(
					std::lround(255 * std::pow(wide.get()[i] / 65535.0, exponent)));
			correctGamma = false;
			return reinterpret_cast<unsigned char*>(wide.release());
		}
		return stbi_load_from_memory(data, size, &sourceWidth, &sourceHeight, &channels, 4);
	}

	ImagePixels loadRasterRGBA(
		const unsigned char* data, size_t size,
		size_t& width, size_t& height,
		MaxSizeInfo* maxSize, Vector2i* baseSize, Vector2i* packedSize)
	{
		if (size > INT_MAX) return nullptr;
		int sourceWidth = 0, sourceHeight = 0;
		const bool isWebP = isWebPImage(data, size);
		bool correctGamma = false;
		unsigned char gammaTable[256];
		ImagePixels pixels;
		if (isWebP)
			pixels.reset(twp_read_from_memory(const_cast<unsigned char*>(data), static_cast<int>(size),
				&sourceWidth, &sourceHeight, twp_FORMAT_RGBA, 0));
		else
			pixels.reset(decodeStbRGBA(data, static_cast<int>(size), sourceWidth, sourceHeight,
				correctGamma, gammaTable));
		if (!pixels) return nullptr;

		const int maxStride = std::numeric_limits<int>::max();
		if (sourceWidth <= 0 || sourceHeight <= 0 || sourceWidth > maxStride / 4)
			return nullptr;

		const Vector2i target = ImageIO::getRasterOutputSize(
			Vector2i(sourceWidth, sourceHeight), maxSize,
			Vector2i(Renderer::getScreenWidth(), Renderer::getScreenHeight()));

		if (target.x() <= 0 || target.y() <= 0 || target.x() > maxStride / 4)
			return nullptr;

		const size_t rowBytes = static_cast<size_t>(target.x()) * 4;
		if (static_cast<size_t>(target.y()) >
			std::numeric_limits<size_t>::max() / rowBytes)
			return nullptr;

		const bool resized = target.x() != sourceWidth || target.y() != sourceHeight;

		if (correctGamma)
			applyGamma(pixels.get(), size_t(sourceWidth) * sourceHeight, gammaTable);

		if (resized)
		{
			auto output = allocateImagePixels(rowBytes * target.y());
			if (!output || !stbir_resize(
				pixels.get(), sourceWidth, sourceHeight, sourceWidth * 4,
				output.get(), target.x(), target.y(), static_cast<int>(rowBytes),
				isWebP ? STBIR_RGBA : STBIR_4CHANNEL, STBIR_TYPE_UINT8,
				STBIR_EDGE_CLAMP, STBIR_FILTER_BOX))
				return nullptr;
			pixels = std::move(output);
		}

		width = target.x();
		height = target.y();

		if (baseSize != nullptr)
			*baseSize = Vector2i(sourceWidth, sourceHeight);

		if (packedSize != nullptr)
			*packedSize = resized ? target : Vector2i(0, 0);

		return pixels;
	}


}

namespace
{
	bool gifSignature(const unsigned char* bytes, size_t length)
	{
		return bytes && length >= 6 && (!memcmp(bytes, "GIF87a", 6) || !memcmp(bytes, "GIF89a", 6));
	}

	// Count the GIF frames and read the first frame delay without decoding any pixels.
	bool gifDelays(const unsigned char* bytes, size_t length, int& frames, int& firstDelay)
	{
		if (!gifSignature(bytes, length) || length < 13)
			return false;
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
			if (tag == 0x3b) return frames > 0;
			if (tag == 0x2c)
			{
				if (!skip(9) || !skipPalette(bytes[pos - 1]) || !skip(1)) return false;
				if (frames++ == 0) firstDelay = delay;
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
}

struct GifAnimation::State
{
	std::shared_ptr<const unsigned char> bytes;
	int length = 0;
	int frames = 0;
	int firstDelay = 100;
	stbi__context stream{};
	stbi__gif gif{};
	int frame = -1;
	std::vector<unsigned char> previous;
	STBIR_RESIZE sampler{};
	Vector2i samplerSize{};

	void reset()
	{
		stbi_image_free(gif.out);
		gif = {};
		frame = -1;
		stbi__start_mem(&stream, bytes.get(), length);
	}

	~State()
	{
		stbir_free_samplers(&sampler);
		stbi_image_free(gif.out);
	}

	void background(unsigned char color[4]) const
	{
		if (gif.transparent >= 0 || !(gif.flags & 128)) return;
		const auto* entry = gif.pal[gif.bgindex];
		color[0] = entry[2]; color[1] = entry[1]; color[2] = entry[0]; color[3] = 255;
	}

	// Some frames cover only part of the picture. Set up the canvas before stb draws.
	void prepareFrame()
	{
		if (frame < 0)
		{
			unsigned char color[4]{};
			background(color);
			for (int i = 0; i < gif.w * gif.h; ++i)
				memcpy(gif.out + 4 * i, color, 4);
		}
		const int width = gif.max_x - gif.start_x;
		// Mode 3 means we must put these pixels back when this frame ends.
		if (((gif.eflags >> 2) & 7) == 3 && width > 0)
		{
			previous.resize(size_t(width) * ((gif.max_y - gif.start_y) / gif.line_size));
			size_t offset = 0;
			for (int y = gif.start_y; y < gif.max_y; y += gif.line_size, offset += width)
				memcpy(previous.data() + offset, gif.out + y + gif.start_x, width);
		}
	}

	bool next()
	{
		if (frame >= 0)
		{
			const int disposal = (gif.eflags >> 2) & 7;
			if ((disposal == 2 || disposal == 3) && gif.max_x > gif.start_x)
			{
				unsigned char color[4]{};
				background(color);
				for (int y = gif.start_y; y < gif.max_y; y += gif.line_size)
				{
					if (disposal == 3)
						memcpy(gif.out + y + gif.start_x, previous.data() + size_t((y - gif.start_y) / gif.line_size) * (gif.max_x - gif.start_x), gif.max_x - gif.start_x);
					else
						for (int x = gif.start_x; x < gif.max_x; x += 4)
							memcpy(gif.out + y + x, color, 4);
				}
			}
			// These settings belong to the frame we just drew. The next frame gets its own.
			if (gif.transparent >= 0) gif.pal[gif.transparent][3] = 255;
			gif.transparent = -1;
			gif.eflags = 0;
		}
		int channels;
		auto pixels = stbi__gif_load_frame(&stream, &gif, &channels, 4, nullptr,
			[](void* state) { static_cast<State*>(state)->prepareFrame(); }, this);
		if (!pixels || pixels == reinterpret_cast<unsigned char*>(&stream)) return false;
		++frame;
		return true;
	}
};

GifAnimation::GifAnimation(std::unique_ptr<State> state) : mState(std::move(state)) {}
GifAnimation::~GifAnimation() = default;

std::unique_ptr<GifAnimation> GifAnimation::open(std::shared_ptr<const unsigned char> bytes, size_t length)
{
	return open(std::move(bytes), length, -1);
}

std::unique_ptr<GifAnimation> GifAnimation::open(std::shared_ptr<const unsigned char> bytes, size_t length, int requiredFrame)
{
	if (!gifSignature(bytes.get(), length) || length < 13 || length > INT_MAX) return nullptr;
	const int w = bytes.get()[6] + 256 * bytes.get()[7];
	const int h = bytes.get()[8] + 256 * bytes.get()[9];
	if (!w || !h || !stbi__mad3sizes_valid(4, w, h, 0)) return nullptr;
	std::unique_ptr<State> state(new State());
	if (requiredFrame >= 0)
	{
		// We only need one frame here, so skip counting the rest.
		if (requiredFrame == INT_MAX) return nullptr;
		state->frames = requiredFrame + 1;
	}
	else if (!gifDelays(bytes.get(), length, state->frames, state->firstDelay))
		return nullptr;
	state->bytes = std::move(bytes);
	state->length = static_cast<int>(length);
	state->reset();
	return std::unique_ptr<GifAnimation>(new GifAnimation(std::move(state)));
}

int GifAnimation::frameCount() const { return mState->frames; }
int GifAnimation::frameDelay() const { return mState->firstDelay; }

Vector2i GifAnimation::sourceSize() const
{
	const auto bytes = mState->bytes.get();
	return Vector2i(bytes[6] + 256 * bytes[7], bytes[8] + 256 * bytes[9]);
}

bool GifAnimation::render(int index, Vector2i target, unsigned char* output)
{
	auto& state = *mState;
	if (!output || index < 0 || index >= state.frames ||
		target.x() <= 0 || target.y() <= 0 || !stbi__mad3sizes_valid(4, target.x(), target.y(), 0)) return false;
	if (index < state.frame) state.reset();
	while (state.frame < index)
		if (!state.next()) { state.reset(); return false; }
	auto& gif = state.gif;
	const int stride = 4 * target.x();
	const bool resize = target != sourceSize();
	if (resize)
	{
		if (target != state.samplerSize)
		{
			stbir_free_samplers(&state.sampler);
			state.samplerSize = {};
			stbir_resize_init(&state.sampler, gif.out, gif.w, gif.h, gif.w * 4,
				output, target.x(), target.y(), stride, STBIR_RGBA, STBIR_TYPE_UINT8);
			stbir_set_filters(&state.sampler, STBIR_FILTER_BOX, STBIR_FILTER_BOX);
			if (!stbir_build_samplers(&state.sampler)) return false;
			state.samplerSize = target;
		}
		else
			stbir_set_buffer_ptrs(&state.sampler, gif.out, gif.w * 4, output, stride);
		if (!stbir_resize_extended(&state.sampler)) return false;
	}
	else
		memcpy(output, gif.out, size_t(gif.h) * stride);
	return true;
}

ImagePixels GifAnimation::renderFrame(int index, MaxSizeInfo* maxSize, size_t& width, size_t& height,
	Vector2i* baseSize, Vector2i* packedSize)
{
	const auto original = sourceSize();
	const auto target = ImageIO::getRasterOutputSize(original, maxSize, Vector2i(Renderer::getScreenWidth(), Renderer::getScreenHeight()));
	if (target.x() <= 0 || target.y() <= 0 || !stbi__mad3sizes_valid(4, target.x(), target.y(), 0)) return nullptr;
	auto pixels = allocateImagePixels(size_t(target.x()) * target.y() * 4);
	if (!pixels || !render(index, target, pixels.get())) return nullptr;
	width = target.x();
	height = target.y();
	if (baseSize) *baseSize = original;
	if (packedSize && target != original) *packedSize = target;
	return pixels;
}

ImagePixels ImageIO::loadFromMemoryRGBA32(const unsigned char * data, const size_t size, size_t & width, size_t & height, MaxSizeInfo* maxSize, Vector2i* baseSize, Vector2i* packedSize, int subImageIndex)
{
	LOG(LogDebug) << "ImageIO::loadFromMemoryRGBA32";

	if (baseSize != nullptr)
		*baseSize = Vector2i(0, 0);

	if (packedSize != nullptr)
		*packedSize = Vector2i(0, 0);

	width = 0;
	height = 0;

	if (data == nullptr || size == 0)
		return nullptr;

	if (gifSignature(data, size))
	{
		// The synchronous call owns the lifetime of the borrowed input.
		auto gif = GifAnimation::open(std::shared_ptr<const unsigned char>(std::shared_ptr<const unsigned char>(), data), size, std::max(0, subImageIndex));
		if (!gif) return nullptr;
		return gif->renderFrame(std::max(0, subImageIndex), maxSize, width, height, baseSize, packedSize);
	}

	if (subImageIndex > 0)
		return nullptr;
	return loadRasterRGBA(data, size, width, height, maxSize, baseSize, packedSize);
}

bool ImageIO::resizeForScraper(const unsigned char* data, int length, int& width, int& height,
	std::vector<unsigned char>& output)
{
	int w, h, channels;
	if (!stbi_info_from_memory(data, length, &w, &h, &channels) || w <= 0 || h <= 0 ||
		width < 0 || height < 0) return false;
	if (!width) width = static_cast<int>(std::min<int64_t>(INT_MAX, int64_t(height) * w / h));
	else if (!height) height = static_cast<int>(std::min<int64_t>(INT_MAX, int64_t(width) * h / w));
	if (w <= width && h <= height) return true;
	if (!width || !height || !stbi__mad3sizes_valid(4, width, height, 0)) return false;
	bool correctGamma = false;
	unsigned char gammaTable[256];
	std::unique_ptr<unsigned char, decltype(&stbi_image_free)> pixels(
		decodeStbRGBA(data, length, w, h, correctGamma, gammaTable), stbi_image_free);
	if (!pixels) return false;
	if (correctGamma)
		applyGamma(pixels.get(), size_t(w) * h, gammaTable);
	output.resize(size_t(width) * height * 4);
	return stbir_resize(pixels.get(), w, h, 0, output.data(), width, height, 0,
		STBIR_4CHANNEL, STBIR_TYPE_UINT8, STBIR_EDGE_CLAMP, STBIR_FILTER_TRIANGLE) != nullptr;
}

Vector2f ImageIO::adjustPictureSizeF(Vector2f imageSize, Vector2f maxSize, bool externSize)
{
	return adjustPictureSizeF(imageSize.x(), imageSize.y(), maxSize.x(), maxSize.y(), externSize);
}

Vector2f ImageIO::adjustPictureSizeF(float cxDIB, float cyDIB, float iMaxX, float iMaxY, bool externSize)
{
	if (externSize)
		return getPictureMinSize(Vector2f(cxDIB, cyDIB), Vector2f(iMaxX, iMaxY));

	if (cxDIB == 0 || cyDIB == 0)
		return Vector2f(cxDIB, cyDIB);

	float xCoef = iMaxX / cxDIB;
	float yCoef = iMaxY / cyDIB;

	cyDIB = cyDIB * std::max(xCoef, yCoef);
	cxDIB = cxDIB * std::max(xCoef, yCoef);

	if (cxDIB > iMaxX)
	{
		cyDIB = cyDIB * iMaxX / cxDIB;
		cxDIB = iMaxX;
	}

	if (cyDIB > iMaxY)
	{
		cxDIB = cxDIB * iMaxY / cyDIB;
		cyDIB = iMaxY;
	}

	return Vector2f(cxDIB, cyDIB);
}

Vector2i ImageIO::adjustPictureSize(Vector2i imageSize, Vector2i maxSize, bool externSize)
{
	if (externSize)
	{
		Vector2f szf = getPictureMinSize(Vector2f(imageSize.x(), imageSize.y()), Vector2f(maxSize.x(), maxSize.y()));
		return Vector2i(szf.x(), szf.y());
	}

	int cxDIB = imageSize.x();
	int cyDIB = imageSize.y();

	if (cxDIB == 0 || cyDIB == 0)
		return imageSize;

	int iMaxX = maxSize.x();
	int iMaxY = maxSize.y();

	double xCoef = (double)iMaxX / (double)cxDIB;
	double yCoef = (double)iMaxY / (double)cyDIB;

#if WIN32
	cyDIB = (int)((double)cyDIB * std::fmax(xCoef, yCoef));
	cxDIB = (int)((double)cxDIB * std::fmax(xCoef, yCoef));
#else
	cyDIB = (int)((double)cyDIB * std::max(xCoef, yCoef));
	cxDIB = (int)((double)cxDIB * std::max(xCoef, yCoef));
#endif

	if (cxDIB > iMaxX)
	{
		cyDIB = (int)((double)cyDIB * (double)iMaxX / (double)cxDIB);
		cxDIB = iMaxX;
	}

	if (cyDIB > iMaxY)
	{
		cxDIB = (int)((double)cxDIB * (double)iMaxY / (double)cyDIB);
		cyDIB = iMaxY;
	}

	return Vector2i(cxDIB, cyDIB);
}

Vector2f ImageIO::getPictureMinSize(Vector2f imageSize, Vector2f maxSize)
{
	if (imageSize.x() == 0 || imageSize.y() == 0)
		return imageSize;

	float cxDIB = maxSize.x();
	float cyDIB = maxSize.y();

	float xCoef = maxSize.x() / imageSize.x();
	float yCoef = maxSize.y() / imageSize.y();

	if (imageSize.x() * yCoef < maxSize.x())
		cyDIB = imageSize.y() * xCoef;
	else
		cxDIB = imageSize.x() * yCoef;

	return Vector2f(cxDIB, cyDIB);
}

bool ImageIO::getMultiBitmapInformation(const std::string& path, int& totalFrames, int& frameTime)
{	
	totalFrames = 1;
	frameTime = 0;

	if (Utils::String::toLower(Utils::FileSystem::getExtension(path)) == ".gif")
	{
		auto source = ResourceManager::getInstance()->getFileData(path);
		int frames = 0;
		int firstDelay = 100;
		if (!gifDelays(source.ptr.get(), source.length, frames, firstDelay) || frames < 2) return false;
		totalFrames = frames;
		frameTime = firstDelay;
		return true;
	}

	return false;
}
