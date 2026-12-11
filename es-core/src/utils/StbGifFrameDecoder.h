#pragma once

// Include this header in the .cpp file that builds stb_image v2.34.
// stb_image normally reads all frames of an animated GIF at once.
// This wrapper lets us request one frame at a time. It reads just far
// enough to draw that frame and keeps its place for the next request.
#include "stb_image.h"
#include <vector>

class StbGifFrameDecoder
{
public:
	StbGifFrameDecoder(const unsigned char* bytes, int length)
	{
		stbi__start_mem(&stream, bytes, length);
	}
	StbGifFrameDecoder(const StbGifFrameDecoder&) = delete;
	StbGifFrameDecoder& operator=(const StbGifFrameDecoder&) = delete;
	~StbGifFrameDecoder() { stbi_image_free(gifState.out); }

	const unsigned char* decodeFrame(int index)
	{
		if (index < 0) return nullptr;
		if (index < currentFrameIndex)
			reset();
		while (currentFrameIndex < index)
		{
			if (!decodeNextFrame())
			{
				reset();
				return nullptr;
			}
		}
		return gifState.out;
	}

private:
	stbi__context stream{};
	stbi__gif gifState{};
	int currentFrameIndex = -1;
	std::vector<unsigned char> previousRegion;

	void reset()
	{
		stbi_image_free(gifState.out);
		gifState = {};
		currentFrameIndex = -1;
		stbi__rewind(&stream);
	}

	void background(unsigned char color[4]) const
	{
		if (gifState.transparent >= 0 || !(gifState.flags & 128)) return;
		const auto* entry = gifState.pal[gifState.bgindex];
		memcpy(color, entry, 3);
		color[3] = 255;
	}

	// Some frames cover only part of the picture. Set up the canvas before stb draws.
	void prepareFrame()
	{
		if (currentFrameIndex < 0)
		{
			unsigned char color[4]{};
			background(color);
			for (int i = 0; i < gifState.w * gifState.h; ++i)
				memcpy(gifState.out + 4 * i, color, 4);
		}
		const int width = gifState.max_x - gifState.start_x;
		// Mode 3 means we must put these pixels back when this frame ends.
		if (((gifState.eflags >> 2) & 7) == 3 && width > 0)
		{
			previousRegion.resize(size_t(width) * ((gifState.max_y - gifState.start_y) / gifState.line_size));
			size_t offset = 0;
			for (int y = gifState.start_y; y < gifState.max_y; y += gifState.line_size, offset += width)
				memcpy(previousRegion.data() + offset, gifState.out + y + gifState.start_x, width);
		}
	}

	void disposePreviousFrame()
	{
		const int rowBytes = gifState.max_x - gifState.start_x;
		const int disposal = (gifState.eflags >> 2) & 7;
		if ((disposal == 2 || disposal == 3) && rowBytes > 0)
		{
			unsigned char color[4]{};
			background(color);
			size_t offset = 0;
			for (int y = gifState.start_y; y < gifState.max_y; y += gifState.line_size, offset += rowBytes)
			{
				if (disposal == 3)
					memcpy(gifState.out + y + gifState.start_x, previousRegion.data() + offset, rowBytes);
				else
					for (int x = gifState.start_x; x < gifState.max_x; x += 4)
						memcpy(gifState.out + y + x, color, 4);
			}
		}
		// These settings belong to the frame we just drew. The next frame gets its own.
		gifState.transparent = -1;
		gifState.eflags = 0;
	}

	bool decodeNextFrame()
	{
		if (currentFrameIndex >= 0)
			disposePreviousFrame();
		else
		{
			if (!stbi__gif_header(&stream, &gifState, nullptr, 0) ||
				!stbi__mad3sizes_valid(4, gifState.w, gifState.h, 0)) return false;
			gifState.out = static_cast<unsigned char*>(stbi__malloc(4 * gifState.w * gifState.h));
			if (!gifState.out) return false;
		}

		int tag;
		while ((tag = stbi__get8(&stream)) == 0x21)
		{
			const int extension = stbi__get8(&stream);
			int length = stbi__get8(&stream);
			if (extension == 0xf9 && length == 4)
			{
				gifState.eflags = stbi__get8(&stream);
				stbi__get16le(&stream); // Timing is read by the GIF metadata scan.
				const int transparent = stbi__get8(&stream);
				gifState.transparent = (gifState.eflags & 1) ? transparent : -1;
				length = stbi__get8(&stream);
			}
			while (length)
			{
				if (length > stream.img_buffer_end - stream.img_buffer) return false;
				stbi__skip(&stream, length);
				length = stbi__get8(&stream);
			}
		}
		if (tag != 0x2c)
			return false;

		const int x = stbi__get16le(&stream);
		const int y = stbi__get16le(&stream);
		const int w = stbi__get16le(&stream);
		const int h = stbi__get16le(&stream);
		if (x + w > gifState.w || y + h > gifState.h) return false;
		gifState.line_size = gifState.w * 4;
		gifState.cur_x = gifState.start_x = x * 4;
		gifState.start_y = y * gifState.line_size;
		gifState.max_x = gifState.start_x + w * 4;
		gifState.max_y = gifState.start_y + h * gifState.line_size;
		gifState.cur_y = w ? gifState.start_y : gifState.max_y;
		gifState.lflags = stbi__get8(&stream);
		const bool interlaced = (gifState.lflags & 0x40) != 0;
		gifState.step = gifState.line_size * (interlaced ? 8 : 1);
		gifState.parse = interlaced ? 3 : 0;
		if (gifState.lflags & 0x80)
		{
			stbi__gif_parse_colortable(&stream, gifState.lpal, 2 << (gifState.lflags & 7));
			gifState.color_table = gifState.lpal[0];
		}
		else if (gifState.flags & 0x80)
			gifState.color_table = gifState.pal[0];
		else
			return false;

		prepareFrame();
		if (!stbi__process_gif_raster(&stream, &gifState)) return false;
		++currentFrameIndex;
		return true;
	}
};
