#include "FFmpegDecoder.h"

#include <algorithm>

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}

namespace
{
	constexpr double ReadAheadSeconds = 0.15;
	constexpr double MaxPrerollSeconds = 0.25;
	constexpr double AudioTargetSeconds = 0.060;
	constexpr double IntroSkipSeconds = 0.7;
	constexpr auto PrerollTimeout = std::chrono::milliseconds(60);
	constexpr auto LateFrameThreshold = std::chrono::milliseconds(50);

	std::chrono::microseconds toMicroseconds(double seconds)
	{
		return std::chrono::microseconds(static_cast<int64_t>(seconds * AV_TIME_BASE));
	}
}

bool VideoTextureSize::isValid() const
{
	constexpr uint64_t MaxPixels = 33554432;
	return width && height && uint64_t(width) * height <= MaxPixels;
}

VideoTextureSize VideoTextureSize::evenFit(unsigned sourceWidth, unsigned sourceHeight) const
{
	// Round width and height separately. The UI keeps the original aspect ratio.
	auto alignDimension = [](unsigned requested, unsigned native)
	{
		const unsigned size = std::min(requested, native);
		if (size < native)
			return size + (size & 1u);

		return size > 1 ? size - (size & 1u) : size;
	};

	return {alignDimension(width, sourceWidth), alignDimension(height, sourceHeight)};
}

VideoFrameBuffer::VideoFrameBuffer(VideoTextureSize textureSize) : size(textureSize)
{
	const size_t bytes = size_t(size.width) * size.height * 4;
	for (auto& surface : surfaces)
		surface.pixels = std::make_unique<uint8_t[]>(bytes + AV_INPUT_BUFFER_PADDING_SIZE);
}

FFmpegDecoder::FFmpegDecoder(const std::string& path, Options options) : mAudio([this](double seconds)
	{
		return waitForAudioSpace(seconds);
	})
{
	mWorker = std::thread([this, path, options]
	{
		if (run(path, options))
			mEnded = true;
		else if (!mCancelled)
			mFailed = true;
	});
}

bool FFmpegDecoder::waitUntil(Clock::time_point deadline, Clock::time_point* playbackNow)
{
	std::unique_lock<std::mutex> guard(mStateMutex);
	while (!mCancelled)
	{
		if (mPaused) mStateChanged.wait(guard);
		else if (mStateChanged.wait_until(guard, deadline + mPausedDuration) == std::cv_status::timeout)
		{
			if (playbackNow) *playbackNow = Clock::now() - mPausedDuration;
			return !mCancelled;
		}
	}
	return false;
}

bool FFmpegDecoder::convertFrame(AVFrame* source)
{
	const int width = mOutput->size.width;
	const int height = mOutput->size.height;
	mScaler = sws_getCachedContext(mScaler, source->width, source->height,
		static_cast<AVPixelFormat>(source->format), width, height, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
	if (!mScaler) return false;
	const int slot = mOutput->frontIndex.load() ^ 1;
	auto& surface = mOutput->surfaces[slot];
	std::lock_guard<std::mutex> guard(surface.mutex);
	uint8_t* pixels[4] = {surface.pixels.get()};
	int strides[4] = {width * 4};
	if (sws_scale(mScaler, source->data, source->linesize, 0, source->height, pixels, strides) != height)
		return false;
	surface.hasFrame = true;
	mOutput->frontIndex = slot;
	mReady = true;
	return true;
}

bool FFmpegDecoder::shouldPresentFrame()
{
	if (!mAudio.isEnabled() || mPendingFrames.size() >= MaxQueuedFrames) return true;
	double span = mPendingFrames.back().seconds - mPendingFrames.front().seconds;
	if (span < ReadAheadSeconds) return false;
	// Keep reading packets until we have enough audio or reach a limit.
	return mReady || span >= MaxPrerollSeconds || Clock::now() >= mPrerollDeadline || mAudio.queuedUntilSeconds() >= AudioTargetSeconds;
}

bool FFmpegDecoder::startClock()
{
	if (mStartTime != Clock::time_point{})
		return true;

	// A menu can pause a new loop before its first frame is ready.
	std::unique_lock<std::mutex> guard(mStateMutex);
	mStateChanged.wait(guard, [this]
	{
		return !mPaused || mCancelled;
	});
	if (mCancelled)
		return false;

	mStartTime = Clock::now();
	mAudio.startPlayback(mStartTime);
	return true;
}

// The audio buffer may fill before the next video frame arrives.
// Start playback if needed so the mixer can read the buffered audio.
bool FFmpegDecoder::waitForAudioSpace(double readSeconds)
{
	if (!startClock())
		return false;
	const double resumeAt = readSeconds + ReadAheadSeconds;
	while (!mPendingFrames.empty() && mPendingFrames.front().seconds <= resumeAt)
	{
		if (!presentNextFrame())
			return false;
	}

	// Wait at least 10 ms before checking the buffer again.
	auto deadline = mStartTime + toMicroseconds(resumeAt);
	{
		std::lock_guard<std::mutex> guard(mStateMutex);
		deadline = std::max(deadline, Clock::now() - mPausedDuration + std::chrono::milliseconds(10));
	}
	return waitUntil(deadline);
}

bool FFmpegDecoder::presentNextFrame()
{
	if (!startClock())
		return false;
	auto& next = mPendingFrames.front();
	auto deadline = mStartTime + toMicroseconds(next.seconds);
	Clock::time_point now;
	if (!waitUntil(deadline, &now)) return false;
	// Skip a late frame only if the next frame is ready to display.
	const bool late = mReady && mAudio.isEnabled() && mPendingFrames.size() > 1 && now - deadline >= LateFrameThreshold &&
		mPendingFrames[1].seconds <= std::chrono::duration<double>(now - mStartTime).count();
	if (!late && !convertFrame(next.frame)) return false;
	av_frame_unref(next.frame);
	mFramePool[mFreeFrameCount++] = next.frame;
	mPendingFrames.pop_front();
	return true;
}

bool FFmpegDecoder::queueFrame(double elapsedSeconds)
{
	// Read ahead so audio is ready on time. Reuse frames without copying pixel data.
	AVFrame* queuedFrame = mFreeFrameCount ? mFramePool[--mFreeFrameCount] : av_frame_alloc();
	if (!queuedFrame) return false;
	av_frame_move_ref(queuedFrame, mFrame);
	mPendingFrames.push_back({queuedFrame, elapsedSeconds});
	if (!mReady && mPendingFrames.size() == 1)
		mPrerollDeadline = Clock::now() + PrerollTimeout;
	while (!mPendingFrames.empty() && shouldPresentFrame())
		if (!presentNextFrame()) return false;
	return true;
}

bool FFmpegDecoder::drainFrames(double videoEndSeconds)
{
	while (!mPendingFrames.empty())
		if (!presentNextFrame()) return false;
	// Keep the final picture visible until the remaining sound has played.
	const double endSeconds = mAudio.isEnabled() ? std::max(videoEndSeconds, mAudio.queuedUntilSeconds()) : videoEndSeconds;
	return waitUntil(mStartTime + toMicroseconds(endSeconds));
}

bool FFmpegDecoder::playAudioOnly()
{
	int id = av_find_best_stream(mFormat, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
	if (id < 0) return false;
	mAudio.open(mFormat, id, true);
	if (mAudio.hasFailed()) return false;
	mPacket = av_packet_alloc();
	if (!mPacket) return false;
	mSourceWidth = mSourceHeight = 1;
	mProbed = true;
	while (!mCancelled)
	{
		int status = av_read_frame(mFormat, mPacket);
		bool eof = status == AVERROR_EOF;
		if (status < 0 && !eof) return false;
		if (eof || mPacket->stream_index == mAudio.streamIndex())
			mAudio.decode(eof ? nullptr : mPacket);
		av_packet_unref(mPacket);
		if (mAudio.hasFailed()) return false;
		double end = mAudio.queuedUntilSeconds();
		if (!mReady && (end >= ReadAheadSeconds || eof))
		{
			if (!startClock())
				return false;
			mReady = true;
		}
		if (mReady && !waitUntil(mStartTime + toMicroseconds(end - (eof ? 0 : ReadAheadSeconds))))
			return false;
		if (eof) return end > 0;
	}
	return false;
}

bool FFmpegDecoder::run(const std::string& path, Options options)
{
	mFormat = avformat_alloc_context();
	if (!mFormat) return false;
	mFormat->interrupt_callback =
	{
		[](void* p) -> int
		{
			return static_cast<FFmpegDecoder*>(p)->mCancelled.load();
		},
		this
	};

	if (avformat_open_input(&mFormat, path.c_str(), nullptr, nullptr) < 0 || avformat_find_stream_info(mFormat, nullptr) < 0) return false;
	int videoStreamIndex = av_find_best_stream(mFormat, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
	// Ignore album covers so they aren't mistaken for a video track
	if (videoStreamIndex >= 0 && (mFormat->streams[videoStreamIndex]->disposition & AV_DISPOSITION_ATTACHED_PIC))
	{
		videoStreamIndex = -1;
		for (unsigned i = 0; i < mFormat->nb_streams; ++i)
		{
			const auto* candidate = mFormat->streams[i];
			if (candidate->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && !(candidate->disposition & AV_DISPOSITION_ATTACHED_PIC))
			{
				videoStreamIndex = static_cast<int>(i);
				break;
			}
		}
	}
	if (videoStreamIndex < 0)
		return options.allowAudioOnly && options.enableAudio && playAudioOnly();
	auto stream = mFormat->streams[videoStreamIndex];
	auto codec = avcodec_find_decoder(stream->codecpar->codec_id);
	if (!codec) return false;
	mCodec = avcodec_alloc_context3(codec);
	mPacket = av_packet_alloc();
	mFrame = av_frame_alloc();
	if (!mCodec || !mPacket || !mFrame || avcodec_parameters_to_context(mCodec, stream->codecpar) < 0) return false;
	mCodec->pkt_timebase = stream->time_base;
	if (avcodec_open2(mCodec, codec, nullptr) < 0) return false;
	mSourceWidth = mCodec->width;
	mSourceHeight = mCodec->height;
	if (mSourceWidth <= 0 || mSourceHeight <= 0) return false;
	const bool canSkipIntro = options.skipIntro && mFormat->duration > IntroSkipSeconds * AV_TIME_BASE;
	const double skipSeconds = canSkipIntro ? IntroSkipSeconds : 0.0;
	mAudio.open(mFormat, videoStreamIndex, options.enableAudio, skipSeconds);
	mProbed = true;
	{
		std::unique_lock<std::mutex> guard(mStateMutex);
		mStateChanged.wait(guard, [&]
		{
			return mOutput || mCancelled.load();
		});
		if (mCancelled) return false;
	}

	return decodeVideo(videoStreamIndex, skipSeconds);
}

bool FFmpegDecoder::decodeVideo(int videoStreamIndex, double skipSeconds)
{
	auto stream = mFormat->streams[videoStreamIndex];
	auto rate = av_guess_frame_rate(mFormat, stream, nullptr);
	double frameDuration = rate.num > 0 && rate.den > 0 ? av_q2d(av_inv_q(rate)) : 1.0 / 30;
	double elapsedSeconds = 0;
	int64_t previousPts = AV_NOPTS_VALUE;

	bool firstFrame = true;
	bool queuedAnyFrame = false;
	while (!mCancelled)
	{
		int status = av_read_frame(mFormat, mPacket);
		bool eof = status == AVERROR_EOF;
		if (!eof && status < 0) return false;
		if (eof) mAudio.decode(nullptr);
		if (!eof && mPacket->stream_index != videoStreamIndex)
		{
			if (mPacket->stream_index == mAudio.streamIndex()) mAudio.decode(mPacket);
			av_packet_unref(mPacket);
			continue;
		}
		status = avcodec_send_packet(mCodec, eof ? nullptr : mPacket);
		av_packet_unref(mPacket);
		if (status < 0) return false;
		while (!mCancelled)
		{
			status = avcodec_receive_frame(mCodec, mFrame);
			if (status == AVERROR(EAGAIN)) break;
			if (status == AVERROR_EOF)
				return queuedAnyFrame && drainFrames(elapsedSeconds + frameDuration - skipSeconds);
			if (status < 0) return false;
			auto pts = mFrame->best_effort_timestamp;
			if (!firstFrame)
			{
				const bool validDelta = previousPts != AV_NOPTS_VALUE && pts != AV_NOPTS_VALUE && pts > previousPts;
				elapsedSeconds += validDelta ? (double(pts) - previousPts) * av_q2d(stream->time_base) : frameDuration;
			}
			previousPts = pts;
			firstFrame = false;
			if (elapsedSeconds < skipSeconds) continue;
			if (!queueFrame(elapsedSeconds - skipSeconds)) return false;
			queuedAnyFrame = true;
		}
		if (eof) return false;
	}
	return false;
}

void FFmpegDecoder::setOutput(VideoFrameBuffer& buffer)
{
	std::lock_guard<std::mutex> guard(mStateMutex);
	mOutput = &buffer;
	mStateChanged.notify_one();
}

void FFmpegDecoder::setPaused(bool value)
{
	std::lock_guard<std::mutex> guard(mStateMutex);
	if (mPaused == value) return;
	mPaused = value;
	if (mStartTime != Clock::time_point{})
	{
		if (mPaused)
			mPauseStart = Clock::now();
		else
			mPausedDuration += Clock::now() - mPauseStart;

		mAudio.setPaused(value, mStartTime + mPausedDuration);
	}
	mStateChanged.notify_one();
}

void FFmpegDecoder::stop()
{
	if (!mWorker.joinable()) return;
	{
		std::lock_guard<std::mutex> guard(mStateMutex);
		mCancelled = true;
	}
	mStateChanged.notify_one();
	mWorker.join();
}

FFmpegDecoder::~FFmpegDecoder()
{
	stop();
	for (auto& next : mPendingFrames) av_frame_free(&next.frame);
	while (mFreeFrameCount) av_frame_free(&mFramePool[--mFreeFrameCount]);
	sws_freeContext(mScaler);
	av_frame_free(&mFrame);
	av_packet_free(&mPacket);
	avcodec_free_context(&mCodec);
	avformat_close_input(&mFormat);
}
