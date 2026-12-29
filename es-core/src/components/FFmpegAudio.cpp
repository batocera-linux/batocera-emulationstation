#include "FFmpegAudio.h"
#include "AudioManager.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
}

namespace
{
	// Match SDL's speaker order for each output channel count.
	const AVChannelLayout OutputLayouts[] =
	{
		AV_CHANNEL_LAYOUT_MONO,
		AV_CHANNEL_LAYOUT_STEREO,
		AV_CHANNEL_LAYOUT_2POINT1,
		AV_CHANNEL_LAYOUT_QUAD,
		AV_CHANNEL_LAYOUT_MASK(5, AV_CH_LAYOUT_QUAD | AV_CH_LOW_FREQUENCY),
		AV_CHANNEL_LAYOUT_5POINT1,
		AV_CHANNEL_LAYOUT_6POINT1,
		AV_CHANNEL_LAYOUT_7POINT1
	};

	constexpr int BufferSeconds = 2;
	constexpr auto MixerStallTimeout = std::chrono::milliseconds(500);
}

int FFmpegAudio::capacityFrames() const
{
	return static_cast<int>(mBuffer.size() / mChannels);
}

bool FFmpegAudio::fail()
{
	mFailed = true;
	return false;
}

void SDLCALL FFmpegAudio::postMix(void*, Uint8* stream, int bytes)
{
	std::lock_guard<std::mutex> lock(sMixerMutex);
	for (auto source : sSources)
		source->mix(stream, bytes / source->mBytesPerFrame);
}

void FFmpegAudio::mix(Uint8* stream, int count)
{
	if (mPaused || mFailed) return;
	auto now = Clock::now();
	int64_t expected = std::chrono::duration<double>(now - mStartTime).count() * mSampleRate;
	// Adjust audio timing only if the difference exceeds two buffers.
	if (expected > mReadFrame + 2 * count)
		mReadFrame = expected;
	if (mReadFrame > expected + 2 * count) return;
	int available = int(std::min<int64_t>(count, std::max<int64_t>(0, mWriteFrame - mReadFrame)));
	const int volume = AudioManager::getVideoVolume();
	for (int n = 0; volume && n < available; )
	{
		int offset = (mReadFrame + n) % capacityFrames();
		int chunk = std::min(available - n, capacityFrames() - offset);
		SDL_MixAudioFormat(stream + mBytesPerFrame * n, reinterpret_cast<Uint8*>(mBuffer.data() + mChannels * offset),
			AUDIO_S16SYS, mBytesPerFrame * chunk, volume);
		n += chunk;
	}
	mReadFrame += count;
	mLastMixerRead = now;
}

bool FFmpegAudio::resampleAndQueue(AVFrame* input)
{
	int samples = input ? input->nb_samples : 0;
	int limit = swr_get_out_samples(mResampler, samples);
	if (limit < 0) return fail();
	mResampled.resize(mChannels * size_t(limit));
	uint8_t* dst = reinterpret_cast<uint8_t*>(mResampled.data());
	int count = swr_convert(mResampler, &dst, limit, input ? const_cast<const uint8_t**>(input->extended_data) : nullptr, samples);
	if (count < 0) return fail();
	if (!count) return true;
	std::unique_lock<std::mutex> lock(sMixerMutex);
	int64_t firstFrame = mWriteFrame;
	if (input && input->best_effort_timestamp != AV_NOPTS_VALUE)
	{
		const int64_t pts = std::llround((input->best_effort_timestamp * av_q2d(mTimeBase) - mOriginSeconds) * mSampleRate);
		if (std::abs(pts - firstFrame) > mSampleRate / 100) firstFrame = pts;
	}
	// Keep up to two seconds of audio in memory. Wait when the buffer is full.
	const int64_t endFrame = firstFrame + count;
	while (mWriteFrame < endFrame)
	{
		mWriteFrame = std::max(mWriteFrame, mReadFrame);
		if (mWriteFrame >= endFrame)
			break;

		const int64_t bufferEnd = mReadFrame + capacityFrames();
		if (mWriteFrame >= bufferEnd)
		{
			const double readSeconds = double(mReadFrame) / mSampleRate;
			lock.unlock();
			if (!mWaitForSpace(readSeconds))
				return false;
			lock.lock();
			// If the mixer stops reading audio, let the video continue without sound.
			if (!mPaused && mWriteFrame >= mReadFrame + capacityFrames() && Clock::now() - mLastMixerRead >= MixerStallTimeout)
				return fail();
			continue;
		}

		const bool silence = mWriteFrame < firstFrame;
		const int offset = mWriteFrame % capacityFrames();
		const int64_t stop = std::min(bufferEnd, silence ? firstFrame : endFrame);
		const int chunk = int(std::min<int64_t>(stop - mWriteFrame, capacityFrames() - offset));
		auto* output = mBuffer.data() + mChannels * offset;
		if (silence)
			std::fill_n(output, mChannels * chunk, 0);
		else
			std::copy_n(mResampled.data() + mChannels * (mWriteFrame - firstFrame), mChannels * chunk, output);
		mWriteFrame += chunk;
	}
	return true;
}

void FFmpegAudio::setPaused(bool value, Clock::time_point epoch)
{
	std::lock_guard<std::mutex> lock(sMixerMutex);
	if (mPaused == value) return;
	mPaused = value;
	if (!mPaused && mRegistered)
	{
		mLastMixerRead = Clock::now();
		mStartTime = epoch;
	}
}

double FFmpegAudio::queuedUntilSeconds()
{
	std::lock_guard<std::mutex> lock(sMixerMutex);
	return mSampleRate > 0 ? double(mWriteFrame) / mSampleRate : 0.0;
}

void FFmpegAudio::open(AVFormatContext* format, int referenceStream, bool enabled, double skipSeconds)
{
	const int id = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, referenceStream, nullptr, 0);
	mHasTrack = id >= 0;
	if (!enabled || !mHasTrack) return;
	mFailed = !openStream(format, id, referenceStream, skipSeconds);
}

bool FFmpegAudio::openStream(AVFormatContext* format, int id, int referenceStream, double skipSeconds)
{
	Uint16 type;
	if (!Mix_QuerySpec(&mSampleRate, &type, &mChannels))
		return false;
	if (type != AUDIO_S16SYS || mChannels < 1 || mChannels > static_cast<int>(SDL_arraysize(OutputLayouts)) || mSampleRate <= 0)
		return false;
	auto stream = format->streams[id];
	const auto* reference = format->streams[referenceStream];
	if (reference->start_time != AV_NOPTS_VALUE) mOriginSeconds = reference->start_time * av_q2d(reference->time_base);
	else if (format->start_time != AV_NOPTS_VALUE) mOriginSeconds = double(format->start_time) / AV_TIME_BASE;
	mOriginSeconds += skipSeconds;
	mTimeBase = stream->time_base;
	auto decoder = avcodec_find_decoder(stream->codecpar->codec_id);
	if (!decoder)
		return false;
	mCodec = avcodec_alloc_context3(decoder);
	mFrame = av_frame_alloc();
	if (!mCodec || !mFrame || avcodec_parameters_to_context(mCodec, stream->codecpar) < 0)
		return false;
	mCodec->pkt_timebase = mTimeBase;
	if (avcodec_open2(mCodec, decoder, nullptr) < 0 || mCodec->sample_rate <= 0)
		return false;
	AVChannelLayout outputLayout = OutputLayouts[mChannels - 1];
	if (swr_alloc_set_opts2(&mResampler, &outputLayout, AV_SAMPLE_FMT_S16, mSampleRate, &mCodec->ch_layout,
		mCodec->sample_fmt, mCodec->sample_rate, 0, nullptr) < 0 || swr_init(mResampler) < 0)
		return false;
	mBytesPerFrame = mChannels * sizeof(int16_t);
	mBuffer.resize(size_t(BufferSeconds) * mChannels * mSampleRate);
	mStreamIndex = id;
	return true;
}

void FFmpegAudio::decode(AVPacket* packet)
{
	if (mFailed || mStreamIndex < 0) return;
	if (avcodec_send_packet(mCodec, packet) < 0)
	{
		fail();
		return;
	}
	for (;;)
	{
		int status = avcodec_receive_frame(mCodec, mFrame);
		if (status == AVERROR(EAGAIN)) return;
		if (status == AVERROR_EOF)
		{
			resampleAndQueue(nullptr);
			return;
		}
		if (status < 0)
		{
			fail();
			return;
		}
		if (!resampleAndQueue(mFrame)) return;
	}
}

void FFmpegAudio::startPlayback(Clock::time_point epoch)
{
	if (mStreamIndex < 0 || mFailed) return;
	std::lock_guard<std::mutex> admin(sRegistrationMutex);
	bool first;
	{
		std::lock_guard<std::mutex> lock(sMixerMutex);
		mStartTime = epoch;
		mLastMixerRead = epoch;
		first = sSources.empty();
		sSources.push_back(this);
		mRegistered = true;
	}
	if (first) Mix_SetPostMix(postMix, nullptr);
}

FFmpegAudio::~FFmpegAudio()
{
	if (mRegistered)
	{
		std::lock_guard<std::mutex> admin(sRegistrationMutex);
		bool last;
		{
			std::lock_guard<std::mutex> lock(sMixerMutex);
			sSources.erase(std::find(sSources.begin(), sSources.end(), this));
			last = sSources.empty();
		}
		if (last) Mix_SetPostMix(nullptr, nullptr);
	}
	swr_free(&mResampler);
	av_frame_free(&mFrame);
	avcodec_free_context(&mCodec);
}
