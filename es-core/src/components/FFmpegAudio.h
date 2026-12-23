#pragma once

#include <SDL_mixer.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <utility>
#include <vector>

extern "C"
{
#include <libavutil/rational.h>
struct AVCodecContext;
struct AVFormatContext;
struct AVFrame;
struct AVPacket;
struct SwrContext;
}

// The decoder writes audio to the buffer. SDL reads it on a separate thread.
// Each audio frame contains one sample per output channel.
class FFmpegAudio
{
	using Clock = std::chrono::steady_clock;

public:
	explicit FFmpegAudio(std::function<bool(double)> waitForSpace) : mWaitForSpace(std::move(waitForSpace))
	{
	}

	~FFmpegAudio();

	void open(AVFormatContext* format, int referenceStream, bool enabled, double skipSeconds = 0);
	void decode(AVPacket* packet);
	void startPlayback(Clock::time_point epoch);
	void setPaused(bool paused, Clock::time_point epoch);
	double queuedUntilSeconds();

	int streamIndex() const
	{
		return mStreamIndex;
	}

	bool hasTrack() const
	{
		return mHasTrack;
	}

	bool hasFailed() const
	{
		return mFailed;
	}

	bool isEnabled() const
	{
		return mStreamIndex >= 0 && !mFailed;
	}

private:
	bool openStream(AVFormatContext* format, int id, int referenceStream, double skipSeconds);
	bool resampleAndQueue(AVFrame* input);
	bool fail();
	int capacityFrames() const;
	void mix(Uint8* stream, int count);
	static void SDLCALL postMix(void*, Uint8* stream, int bytes);

	// Release the mixer lock before calling Mix_SetPostMix.
	// SDL may wait for the audio callback, which needs the same lock.
	inline static std::mutex sRegistrationMutex;
	inline static std::mutex sMixerMutex;
	inline static std::vector<FFmpegAudio*> sSources;

	const std::function<bool(double)> mWaitForSpace;
	AVCodecContext* mCodec = nullptr;
	AVFrame* mFrame = nullptr;
	SwrContext* mResampler = nullptr;
	AVRational mTimeBase{};
	int mStreamIndex = -1;
	bool mHasTrack = false;
	std::atomic<bool> mFailed{false};
	int mSampleRate = 0;
	int mChannels = 0;
	int mBytesPerFrame = 0;
	double mOriginSeconds = 0;
	std::vector<int16_t> mResampled;
	std::vector<int16_t> mBuffer;
	int64_t mReadFrame = 0;
	int64_t mWriteFrame = 0;
	Clock::time_point mStartTime;
	Clock::time_point mLastMixerRead;
	bool mRegistered = false;
	bool mPaused = false;
};
