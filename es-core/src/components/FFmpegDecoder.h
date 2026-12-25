#pragma once

#include "FFmpegAudio.h"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

struct SwsContext;

struct VideoTextureSize
{
	unsigned width, height;

	bool isValid() const;
	VideoTextureSize evenFit(unsigned sourceWidth, unsigned sourceHeight) const;
};

// The UI reuses both buffers when the video loops.
// The decoder switches buffers after it finishes writing a frame.
struct VideoFrameBuffer
{
	struct Surface
	{
		std::unique_ptr<uint8_t[]> pixels;
		std::mutex mutex;
		std::atomic<bool> hasFrame{false};
	};

	explicit VideoFrameBuffer(VideoTextureSize textureSize);
	const VideoTextureSize size;
	Surface surfaces[2];
	std::atomic<int> frontIndex{0};
};

class FFmpegDecoder
{
public:
	struct Options
	{
		bool enableAudio = false;
		bool skipIntro = false;
		bool allowAudioOnly = false;
	};

	FFmpegDecoder(const std::string& path, Options options);
	~FFmpegDecoder();

	void setOutput(VideoFrameBuffer& buffer);
	void setPaused(bool paused);
	bool isProbed() const
	{
		return mProbed;
	}

	bool isReady() const
	{
		return mReady;
	}

	bool hasEnded() const
	{
		return mEnded;
	}

	bool hasFailed() const
	{
		return mFailed;
	}

	bool hasAudioTrack() const
	{
		return mProbed && mAudio.hasTrack();
	}

	bool isAudioEnabled() const
	{
		return mProbed && mAudio.isEnabled();
	}

	// Dimensions become available when isProbed() returns true.
	int sourceWidth() const
	{
		return mSourceWidth;
	}

	int sourceHeight() const
	{
		return mSourceHeight;
	}

private:
	using Clock = std::chrono::steady_clock;
	struct QueuedFrame
	{
		AVFrame* frame;
		double seconds;
	};

	bool run(const std::string& path, Options options);
	bool playAudioOnly();
	bool decodeVideo(int videoStreamIndex, double skipSeconds);
	bool queueFrame(double elapsedSeconds);
	bool shouldPresentFrame();
	bool startClock();
	bool waitForAudioSpace(double readSeconds);
	bool presentNextFrame();
	bool convertFrame(AVFrame* source);
	bool drainFrames(double videoEndSeconds);
	bool waitUntil(Clock::time_point deadline, Clock::time_point* playbackNow = nullptr);
	void stop();

	std::thread mWorker;
	std::mutex mStateMutex;
	std::condition_variable mStateChanged;
	std::atomic<bool> mCancelled{false};
	std::atomic<bool> mProbed{false};
	std::atomic<bool> mReady{false};
	std::atomic<bool> mEnded{false};
	std::atomic<bool> mFailed{false};
	bool mPaused = false;
	Clock::time_point mPauseStart;
	Clock::duration mPausedDuration{};
	Clock::time_point mStartTime{};
	Clock::time_point mPrerollDeadline{};

	FFmpegAudio mAudio;
	AVFormatContext* mFormat = nullptr;
	AVCodecContext* mCodec = nullptr;
	AVPacket* mPacket = nullptr;
	AVFrame* mFrame = nullptr;
	SwsContext* mScaler = nullptr;
	int mSourceWidth = 0;
	int mSourceHeight = 0;
	VideoFrameBuffer* mOutput = nullptr;

	static constexpr size_t MaxQueuedFrames = 12;
	std::deque<QueuedFrame> mPendingFrames;
	std::array<AVFrame*, MaxQueuedFrames> mFramePool{};
	size_t mFreeFrameCount = 0;
};
