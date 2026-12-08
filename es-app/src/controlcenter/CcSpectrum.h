#pragma once
#ifndef ES_APP_CONTROLCENTER_CCSPECTRUM_H
#define ES_APP_CONTROLCENTER_CCSPECTRUM_H

#include <mutex>
#include <vector>

struct pa_threaded_mainloop;
struct pa_context;
struct pa_stream;

// Records what the default sink plays from its monitor and splits it into a few frequency bands.
class CcSpectrum
{
public:
	static const int BANDS = 5;

	CcSpectrum();
	~CcSpectrum();

	void start();
	void stop();

	// 0 to 1 per band, low to high, false while there is nothing recorded
	bool getLevels(float* levels);

private:
	static void onContextState(pa_context* context, void* userdata);
	static void onRead(pa_stream* stream, size_t length, void* userdata);
	void analyse();

	pa_threaded_mainloop* mLoop;
	pa_context* mContext;
	pa_stream* mStream;

	std::vector<float> mSamples;
	float mAverage[BANDS];
	bool mAveraged;

	std::mutex mLock;
	float mLevels[BANDS];
	bool mValid;
};

#endif
