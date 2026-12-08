#include "controlcenter/CcSpectrum.h"

#include "Log.h"
#include "math/Misc.h"

#include <algorithm>
#include <cmath>
#include <complex>

#ifdef _ENABLE_PULSE_
#include <pulse/pulseaudio.h>
#endif

static const int RATE = 16000;
static const int FFT_SIZE = 512;
static const float EDGES[CcSpectrum::BANDS + 1] = { 40, 150, 400, 1000, 2500, 6000 };
static const float SILENCE = 0.01f;
static const float AVERAGE_RATE = 0.03f;
static const float SWING_DB = 8.0f;

CcSpectrum::CcSpectrum() : mLoop(nullptr), mContext(nullptr), mStream(nullptr), mAveraged(false), mValid(false)
{
	std::fill(mLevels, mLevels + BANDS, 0.0f);
}

CcSpectrum::~CcSpectrum()
{
	stop();
}

void CcSpectrum::start()
{
#ifdef _ENABLE_PULSE_
	if (mLoop)
		return;

	mLoop = pa_threaded_mainloop_new();
	mContext = pa_context_new(pa_threaded_mainloop_get_api(mLoop), "EmulationStation control center");
	pa_context_set_state_callback(mContext, onContextState, this);

	if (pa_context_connect(mContext, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0 || pa_threaded_mainloop_start(mLoop) < 0)
	{
		LOG(LogError) << "CcSpectrum: can't connect to the sound server";
		stop();
	}
#endif
}

void CcSpectrum::stop()
{
#ifdef _ENABLE_PULSE_
	if (!mLoop)
		return;

	pa_threaded_mainloop_stop(mLoop);

	if (mStream)
	{
		pa_stream_disconnect(mStream);
		pa_stream_unref(mStream);
		mStream = nullptr;
	}

	pa_context_disconnect(mContext);
	pa_context_unref(mContext);
	mContext = nullptr;

	pa_threaded_mainloop_free(mLoop);
	mLoop = nullptr;
	mSamples.clear();
	mAveraged = false;
#endif

	std::lock_guard<std::mutex> lock(mLock);
	mValid = false;
}

bool CcSpectrum::getLevels(float* levels)
{
	std::lock_guard<std::mutex> lock(mLock);
	if (mValid)
		std::copy(mLevels, mLevels + BANDS, levels);

	return mValid;
}

void CcSpectrum::onContextState(pa_context* context, void* userdata)
{
#ifdef _ENABLE_PULSE_
	auto self = (CcSpectrum*)userdata;

	switch (pa_context_get_state(context))
	{
	case PA_CONTEXT_READY:
	{
		pa_sample_spec spec = { PA_SAMPLE_FLOAT32NE, RATE, 1 };
		self->mStream = pa_stream_new(context, "Music levels", &spec, nullptr);
		pa_stream_set_read_callback(self->mStream, onRead, self);

		pa_buffer_attr attr;
		attr.maxlength = (uint32_t)-1;
		attr.tlength = (uint32_t)-1;
		attr.prebuf = (uint32_t)-1;
		attr.minreq = (uint32_t)-1;
		attr.fragsize = FFT_SIZE / 2 * sizeof(float);

		if (pa_stream_connect_record(self->mStream, "@DEFAULT_MONITOR@", &attr, PA_STREAM_ADJUST_LATENCY) < 0)
		{
			LOG(LogError) << "CcSpectrum: can't record the default monitor : " << pa_strerror(pa_context_errno(context));
		}
		break;
	}
	case PA_CONTEXT_FAILED:
		LOG(LogError) << "CcSpectrum: connection failure : " << pa_strerror(pa_context_errno(context));
		break;
	default:
		break;
	}
#endif
}

void CcSpectrum::onRead(pa_stream* stream, size_t length, void* userdata)
{
#ifdef _ENABLE_PULSE_
	auto self = (CcSpectrum*)userdata;
	auto& samples = self->mSamples;

	const void* data;
	while (pa_stream_peek(stream, &data, &length) == 0 && length > 0)
	{
		// a hole in the stream is silence
		if (data == nullptr)
			samples.insert(samples.end(), length / sizeof(float), 0.0f);
		else
			samples.insert(samples.end(), (const float*)data, (const float*)data + length / sizeof(float));

		pa_stream_drop(stream);
	}

	// only the newest window matters, with half of it kept for the next one
	if (samples.size() >= FFT_SIZE)
	{
		samples.erase(samples.begin(), samples.end() - FFT_SIZE);
		self->analyse();
		samples.erase(samples.begin(), samples.begin() + FFT_SIZE / 2);
	}
#endif
}

void CcSpectrum::analyse()
{
	std::vector<std::complex<float>> f(FFT_SIZE);
	for (int i = 0; i < FFT_SIZE; i++)
		f[i] = mSamples[i] * (0.5f - 0.5f * std::cos(2.0f * (float)ES_PI * i / (FFT_SIZE - 1)));

	for (int i = 1, j = 0; i < FFT_SIZE; i++)
	{
		int bit = FFT_SIZE >> 1;
		for (; j & bit; bit >>= 1)
			j ^= bit;

		j ^= bit;
		if (i < j)
			std::swap(f[i], f[j]);
	}

	for (int len = 2; len <= FFT_SIZE; len <<= 1)
	{
		auto w = std::polar(1.0f, -2.0f * (float)ES_PI / len);
		for (int i = 0; i < FFT_SIZE; i += len)
		{
			std::complex<float> wk(1.0f);
			for (int k = 0; k < len / 2; k++, wk *= w)
			{
				auto u = f[i + k];
				auto v = f[i + k + len / 2] * wk;
				f[i + k] = u + v;
				f[i + k + len / 2] = u - v;
			}
		}
	}

	// summed over bands about an octave and a half wide, so music's falling highs still show
	float bands[BANDS];
	float loudest = 0;
	for (int b = 0; b < BANDS; b++)
	{
		int lo = (int)(EDGES[b] * FFT_SIZE / RATE);
		int hi = std::max(lo + 1, (int)(EDGES[b + 1] * FFT_SIZE / RATE));

		float energy = 0;
		for (int k = lo; k < hi; k++)
			energy += std::norm(f[k]);

		loudest = std::max(loudest, std::sqrt(energy));
		bands[b] = 10.0f * std::log10(std::max(energy, 1e-12f));
	}

	// mastered music barely changes in loudness, so each band is shown against its own recent average
	if (!mAveraged)
		std::copy(bands, bands + BANDS, mAverage);

	mAveraged = true;

	std::lock_guard<std::mutex> lock(mLock);
	for (int b = 0; b < BANDS; b++)
	{
		mAverage[b] += (bands[b] - mAverage[b]) * AVERAGE_RATE;
		mLevels[b] = loudest < SILENCE ? 0.0f : std::min(1.0f, std::max(0.0f, 0.5f + (bands[b] - mAverage[b]) / SWING_DB));
	}

	mValid = true;
}
