#include "FFmpegThumbnail.h"
#include "FFmpegDecoder.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <vector>
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "utils/stb_image_write.h"

extern "C"
{
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}

namespace
{
	constexpr double ThumbnailTimeSeconds = 1.5;

	struct ThumbnailDecoder
	{
		using Clock = std::chrono::steady_clock;
		Clock::time_point deadline = Clock::now() + std::chrono::seconds(10);
		AVFormatContext* input = avformat_alloc_context();
		AVCodecContext* codecContext = nullptr;
		AVPacket* packet = av_packet_alloc();
		AVFrame* frame = av_frame_alloc();
		AVFrame* selectedFrame = av_frame_alloc();

		~ThumbnailDecoder()
		{
			av_frame_free(&selectedFrame);
			av_frame_free(&frame);
			av_packet_free(&packet);
			avcodec_free_context(&codecContext);
			avformat_close_input(&input);
		}

		bool read(const std::string& path)
		{
			if (!input || !packet || !frame || !selectedFrame) return false;
			input->interrupt_callback =
			{
				[](void* p) -> int
				{
					return Clock::now() >= static_cast<ThumbnailDecoder*>(p)->deadline;
				},
				this
			};

			if (avformat_open_input(&input, path.c_str(), nullptr, nullptr) < 0 || avformat_find_stream_info(input, nullptr) < 0) return false;
			int id = av_find_best_stream(input, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
			if (id < 0) return false;
			auto stream = input->streams[id];
			auto codec = avcodec_find_decoder(stream->codecpar->codec_id);
			if (!codec) return false;
			codecContext = avcodec_alloc_context3(codec);
			if (!codecContext || avcodec_parameters_to_context(codecContext, stream->codecpar) < 0 || avcodec_open2(codecContext, codec, nullptr) < 0) return false;

			// Keep the final frame for clips shorter than the 1.5s preview offset.
			int64_t firstPts = AV_NOPTS_VALUE;
			while (Clock::now() < deadline)
			{
				int status = av_read_frame(input, packet);
				bool eof = status == AVERROR_EOF;
				if (!eof && status < 0) return false;
				if (!eof && packet->stream_index != id)
				{
					av_packet_unref(packet);
					continue;
				}
				status = avcodec_send_packet(codecContext, eof ? nullptr : packet);
				av_packet_unref(packet);
				if (status < 0) return false;
				for (;;)
				{
					status = avcodec_receive_frame(codecContext, frame);
					if (status == AVERROR_EOF) return selectedFrame->width > 0;
					if (status == AVERROR(EAGAIN)) break;
					if (status < 0) return false;
					auto pts = frame->best_effort_timestamp;
					if (firstPts == AV_NOPTS_VALUE) firstPts = pts;
					av_frame_unref(selectedFrame);
					av_frame_move_ref(selectedFrame, frame);
					if (pts == AV_NOPTS_VALUE || (double(pts) - firstPts) * av_q2d(stream->time_base) >= ThumbnailTimeSeconds)
						return true;
				}
				if (eof) break;
			}
			return false;
		}
	};
}

bool FFmpegThumbnail::save(const std::string& video, const std::string& destination)
{
	ThumbnailDecoder decoder;
	if (!decoder.read(video)) return false;
	auto frame = decoder.selectedFrame;
	int width = frame->width, height = frame->height;
	if (width <= 0 || height <= 0 || width > 65535 || height > 65535)
		return false;
	const VideoTextureSize size{static_cast<unsigned>(width), static_cast<unsigned>(height)};
	if (!size.isValid())
		return false;
	std::vector<uint8_t> rgbPixels(size_t(width) * height * 3 + 64);
	auto scaler = sws_getContext(width, height, static_cast<AVPixelFormat>(frame->format),
		width, height, AV_PIX_FMT_RGB24, SWS_BILINEAR, nullptr, nullptr, nullptr);
	if (!scaler) return false;
	uint8_t* dest[4] = {rgbPixels.data()};
	int stride[4] = {width * 3};
	int rows = sws_scale(scaler, frame->data, frame->linesize, 0, height, dest, stride);
	sws_freeContext(scaler);
	if (rows != height) return false;

	auto path = std::filesystem::u8path(destination);
	auto temporaryPath = path;
	temporaryPath += ".part";
	std::ofstream file(temporaryPath, std::ios::binary);
	if (!file) return false;
	auto write = [](void* f, void* data, int size)
	{
		static_cast<std::ofstream*>(f)->write(static_cast<const char*>(data), size);
	};
	bool encoded = stbi_write_jpg_to_func(write, &file, width, height, 3, rgbPixels.data(), 90);
	file.close();
	std::error_code error;
	if (encoded && file)
	{
		std::filesystem::rename(temporaryPath, path, error);
		if (!error) return true;
	}
	std::filesystem::remove(temporaryPath, error);
	return false;
}
