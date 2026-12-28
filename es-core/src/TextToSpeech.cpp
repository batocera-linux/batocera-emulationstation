#include "TextToSpeech.h"
#include "Log.h"
#include "LocaleES.h"
#include "Settings.h"

#if WIN32
#include "SystemConf.h"
#include <sapi.h>
#include <sphelper.h>
#include <thread>

#pragma comment(lib, "sapi.lib")

void TextToSpeech::SpeakThread()
{
	if (FAILED(::CoInitializeEx(NULL, COINITBASE_MULTITHREADED)))
		return;

	ISpVoice* pVoice = NULL;
	HRESULT hr = CoCreateInstance(CLSID_SpVoice, NULL, CLSCTX_ALL, IID_ISpVoice, (void **)&pVoice);
	if (!SUCCEEDED(hr))
		return;

	m_isAvailable = true;
	
	while (true)
	{
		std::unique_lock<std::mutex> lock(mMutex);
		mEvent.wait(lock, [this]() { return mShouldTerminate || !mSpeechQueue.empty(); });

		if (mShouldTerminate)
			break;

		SpeakItem* item = nullptr;

		if (!mSpeechQueue.empty())
		{
			item = mSpeechQueue.front();
			mSpeechQueue.pop_front();
		}

		lock.unlock();

		if (item != nullptr)
		{
			pVoice->Speak(Utils::String::convertToWideString(item->text).c_str(), SPF_ASYNC | SPF_IS_XML | (item->expand ? 0 : SPF_PURGEBEFORESPEAK), NULL);
			delete item;
		}
	}

	pVoice->Pause();
	pVoice->Release();
}
#elif defined(_ENABLE_TTS_)
#include <espeak/speak_lib.h>
#ifdef __linux__
#define SDL_SPEECH_PLAYER
#include <SDL_mixer.h>
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#endif
#endif

std::weak_ptr<TextToSpeech> TextToSpeech::sInstance;

#ifdef SDL_SPEECH_PLAYER
class TextToSpeech::SpeechPlayer
{
public:
	explicit SpeechPlayer(int sampleRate) : mSampleRate(sampleRate), mWorker(&SpeechPlayer::run, this) {}

	~SpeechPlayer()
	{
		{
			std::lock_guard<std::mutex> lock(mMutex);
			mQuit = true;
		}
		mChanged.notify_one();
		mWorker.join();
		if (mAudio)
			SDL_FreeAudioStream(mAudio);
	}

	void setOutput(bool enabled)
	{
		if (!enabled)
			Mix_SetPostMix(nullptr, nullptr);

		int rate = 0;
		int channels = 0;
		Uint16 format = 0;
		{
			std::lock_guard<std::mutex> lock(mMutex);
			if (!enabled)
			{
				cancelLocked();
				if (mAudio)
					SDL_FreeAudioStream(mAudio);
				mAudio = nullptr;
			}
			else if (Mix_QuerySpec(&rate, &format, &channels))
			{
				mAudio = SDL_NewAudioStream(AUDIO_S16SYS, 1, mSampleRate, format, channels, rate);
				mFormat = format;
				mBufferLimit = rate * channels * (SDL_AUDIO_BITSIZE(format) / 8) * 70 / 1000;
			}
		}
		if (enabled && mAudio != nullptr)
			Mix_SetPostMix(&SpeechPlayer::mix, this);
		mChanged.notify_one();
	}

	void cancel()
	{
		{
			std::lock_guard<std::mutex> lock(mMutex);
			cancelLocked();
		}
		mChanged.notify_one();
	}

	void setVoice(const std::string& voice)
	{
		if (!voice.empty())
			mVoice = voice;
	}

	void speak(std::string text, bool expand)
	{
		const auto settings = Settings::getInstance();
		const int rate = std::max<int>(MIN_RATE, std::min<int>(MAX_RATE, settings->getInt("TTSRate")));
		const int pitch = std::max<int>(MIN_PITCH, std::min<int>(MAX_PITCH, settings->getInt("TTSPitch")));
		const int volume = std::max<int>(MIN_VOLUME, std::min<int>(MAX_VOLUME, settings->getInt("TTSVolume")));
		const int punctuation = settings->getInt("TTSPunctuation");
		{
			std::lock_guard<std::mutex> lock(mMutex);
			if (!expand)
				cancelLocked();
			mQueue.push_back({std::move(text), mVoice, rate, pitch, volume, punctuation});
		}
		mChanged.notify_one();
	}

private:
	struct Utterance
	{
		std::string text;
		std::string voice;
		int rate;
		int pitch;
		int volume;
		int punctuation;
	};

	void cancelLocked()
	{
		++mGeneration;
		mQueue.clear();
		if (mAudio)
			SDL_AudioStreamClear(mAudio);
	}

	static void mix(void* userdata, Uint8* output, int length)
	{
		auto& player = *static_cast<SpeechPlayer*>(userdata);
		int bytesRead = 0;
		{
			std::lock_guard<std::mutex> lock(player.mMutex);
			Uint8 speech[4096];
			for (int offset = 0; player.mAudio && offset < length;)
			{
				const auto count = SDL_AudioStreamGet(player.mAudio, speech,
					std::min<int>(sizeof(speech), length - offset));
				if (count <= 0)
					break;
				SDL_MixAudioFormat(output + offset, speech, player.mFormat, count, SDL_MIX_MAXVOLUME);
				offset += count;
				bytesRead += count;
			}
		}
		if (bytesRead > 0)
			player.mChanged.notify_one();
	}

	static int synthCallback(short* pcm, int count, espeak_EVENT*)
	{
		if (sSynthesizer == nullptr)
			return 1;
		return sSynthesizer->writeSamples(pcm, count);
	}

	int writeSamples(short* pcm, int count)
	{
		std::unique_lock<std::mutex> lock(mMutex);
		mChanged.wait(lock, [this]
		{
			return mQuit || mWriting != mGeneration || !mAudio || SDL_AudioStreamAvailable(mAudio) < mBufferLimit;
		});
		if (mQuit || mWriting != mGeneration || !mAudio)
			return 1;
		if (pcm && count > 0)
			return SDL_AudioStreamPut(mAudio, pcm, count * sizeof(*pcm)) != 0;
		return 0;
	}

	void synthesize(const Utterance& speech)
	{
		if (speech.voice != mCurrentVoice && espeak_SetVoiceByName(speech.voice.c_str()) == EE_OK)
			mCurrentVoice = speech.voice;
		espeak_SetParameter(espeakRATE, speech.rate, 0);
		espeak_SetParameter(espeakPITCH, speech.pitch, 0);
		espeak_SetParameter(espeakVOLUME, speech.volume, 0);
		espeak_SetParameter(espeakCAPITALS, 0, 0);
		if (speech.punctuation == PUNCT_SOME || speech.punctuation == PUNCT_MOST)
		{
			espeak_SetPunctuationList(speech.punctuation == PUNCT_SOME ? L"@#%&*/\\_+=<>" :
				L"@#%&*/\\_+=<>!?.,:;()[]{}\"'-$^~\x60|\u2026\u2013\u2014\u2018\u2019\u201c\u201d");
			espeak_SetParameter(espeakPUNCTUATION, espeakPUNCT_SOME, 0);
		}
		else
			espeak_SetParameter(espeakPUNCTUATION, speech.punctuation == PUNCT_ALL ? espeakPUNCT_ALL : espeakPUNCT_NONE, 0);

		espeak_Synth(speech.text.c_str(), speech.text.size() + 1, 0, POS_CHARACTER, 0, espeakCHARS_UTF8, nullptr, nullptr);
	}

	void run()
	{
		sSynthesizer = this;
		espeak_SetSynthCallback(&SpeechPlayer::synthCallback);
		std::unique_lock<std::mutex> lock(mMutex);
		for (;;)
		{
			mChanged.wait(lock, [this] { return mQuit || (mAudio && !mQueue.empty()); });
			if (mQuit)
				break;
			auto speech = std::move(mQueue.front());
			mQueue.pop_front();
			mWriting = mGeneration;
			mSynthesizing = true;
			lock.unlock();
			synthesize(speech);
			lock.lock();
			if (mWriting == mGeneration && mAudio)
				SDL_AudioStreamFlush(mAudio);
			mSynthesizing = false;
		}
		sSynthesizer = nullptr;
	}

	static thread_local SpeechPlayer* sSynthesizer;
	const int mSampleRate;
	std::string mVoice = "default";
	std::string mCurrentVoice;
	std::deque<Utterance> mQueue;
	std::mutex mMutex;
	std::condition_variable mChanged;
	SDL_AudioStream* mAudio = nullptr;
	Uint16 mFormat = AUDIO_S16SYS;
	int mBufferLimit = 0;
	uint64_t mGeneration = 0;
	uint64_t mWriting = 0;
	bool mSynthesizing = false;
	bool mQuit = false;
	std::thread mWorker;
};

thread_local TextToSpeech::SpeechPlayer* TextToSpeech::SpeechPlayer::sSynthesizer = nullptr;
#endif

TextToSpeech::TextToSpeech()
{
	m_isAvailable = false;
	m_initialized = false;
	m_enabled = false;

	init();
}

TextToSpeech::~TextToSpeech()
{
	deinit();
}

std::shared_ptr<TextToSpeech> & TextToSpeech::getInstance()
{
	//check if an TextToSpeech instance is already created, if not create one
	static std::shared_ptr<TextToSpeech> sharedInstance = sInstance.lock();
	if (sharedInstance == nullptr) 
	{
		sharedInstance.reset(new TextToSpeech);
		sInstance = sharedInstance;
	}
	return sharedInstance;
}

void TextToSpeech::init()
{
	if (m_initialized)
		return;

#if WIN32
	mShouldTerminate = false;
	mSpeakThread = new std::thread(&TextToSpeech::SpeakThread, this);
	m_initialized = true;
#elif defined(_ENABLE_TTS_)	
	#ifdef SDL_SPEECH_PLAYER
	const int sampleRate = espeak_Initialize(AUDIO_OUTPUT_SYNCHRONOUS, 20, nullptr, espeakINITIALIZE_DONT_EXIT);
	m_isAvailable = sampleRate > 0;
	if (m_isAvailable)
		mSpeechPlayer.reset(new SpeechPlayer(sampleRate));
#else
	m_isAvailable = espeak_Initialize(AUDIO_OUTPUT_PLAYBACK, 0, nullptr, espeakINITIALIZE_DONT_EXIT) > 0;
#endif
	if (!m_isAvailable)
		return;

	m_initialized = true;

	char* envv = getenv("LANGUAGE");
	if (envv != nullptr && std::string(envv).length() >= 4) 
		setLanguage(envv);
	else
	{
		envv = getenv("LANG");
		if (envv != nullptr && std::string(envv).length() >= 4)					
			setLanguage(envv);					
	}	
#endif
}

void TextToSpeech::deinit()
{
	if (!m_initialized)
		return;

	m_enabled = false;

#if WIN32

	if (mSpeakThread != nullptr)
	{
		mShouldTerminate = true;

		mEvent.notify_all();

		mSpeakThread->join();
		delete mSpeakThread;
		mSpeakThread = nullptr;
	}

	for (auto item : mSpeechQueue)
		delete item;

	mSpeechQueue.clear();

#elif defined(SDL_SPEECH_PLAYER)
	mSpeechPlayer->setOutput(false);
	mSpeechPlayer.reset();
	espeak_Terminate();
#elif defined(_ENABLE_TTS_)
	if (espeak_Terminate() != EE_OK) {
		LOG(LogError) << "TTS::deinit() - Failed to terminate";
	}
#endif
	m_initialized = false;
}

bool TextToSpeech::isAvailable()
{
	return m_isAvailable;
}

bool TextToSpeech::isEnabled()
{
	return m_enabled;
}

void TextToSpeech::setAudioOutput(bool enabled)
{
#ifdef SDL_SPEECH_PLAYER
	if (mSpeechPlayer)
		mSpeechPlayer->setOutput(enabled);
#endif
}

void TextToSpeech::enable(bool v, bool playSay)
{
#ifdef SDL_SPEECH_PLAYER
	if (!m_isAvailable || v == m_enabled)
		return;
	if (playSay)
	{
		m_enabled = true;
		say(v ? _("SCREEN READER ENABLED") : _("SCREEN READER DISABLED"));
	}
	else if (!v)
		mSpeechPlayer->cancel();
	m_enabled = v;
#else
	if (v == m_enabled)
	{
		if (!v && m_initialized)
			deinit();

		return;
	}

	if (v && !m_initialized)
	{
		init();

		if (!m_initialized)
			return;
	}

	if (m_isAvailable && playSay)
	{
		m_enabled = true; // Force
		say(v ? _("SCREEN READER ENABLED") : _("SCREEN READER DISABLED"));
	}

	m_enabled = v;

	if (!v)
		deinit();
#endif
}

bool TextToSpeech::toogle() 
{
	enable(!m_enabled);
	return m_enabled;
}

void TextToSpeech::setLanguage(const std::string language) 
{
	if (m_isAvailable == false)
		return;

#ifdef _ENABLE_TTS_
	std::string voice = "default";
	std::string language_part1 = language.substr(0, 5);

	// espeak --voices
	//if(language_part1 == "ar_YE") voice = "";
	if (language_part1 == "ca_ES") voice = "catalan";
	if (language_part1 == "cy_GB") voice = "welsh";
	if (language_part1 == "de_DE") voice = "german";
	if (language_part1 == "el_GR") voice = "greek";
	if (language_part1 == "es_ES") voice = "spanish";
	if (language_part1 == "es_MX") voice = "spanish-latin-am";
	//if(language_part1 == "eu_ES") voice = "";
	if (language_part1 == "fi_FI") voice = "finnish";
	if (language_part1 == "fr_FR") voice = "french";
	if (language_part1 == "hu_HU") voice = "hungarian";
	if (language_part1 == "id_ID") voice = "";
	if (language_part1 == "it_IT") voice = "italian";
	//if(language_part1 == "ja_JP") voice = "";
	//if(language_part1 == "ko_KR") voice = "";
	if (language_part1 == "nb_NO") voice = "norwegian";
	if (language_part1 == "nl_NL") voice = "dutch";
	if (language_part1 == "nn_NO") voice = "norwegian";
	//if(language_part1 == "oc_FR") voice = "";
	if (language_part1 == "pl_PL") voice = "polish";
	if (language_part1 == "pt_BR") voice = "brazil";
	if (language_part1 == "pt_PT") voice = "portugal";
	if (language_part1 == "ru_RU") voice = "russian";
	//if (language_part1 == "sk_SK") voice = "";
	if (language_part1 == "sv_SE") voice = "swedish";
	if (language_part1 == "tr_TR") voice = "turkish";
	//if(language_part1 == "uk_UA") voice = "";
	if (language_part1 == "zh_CN") voice = "Mandarin"; // or cantonese ?
	if (language_part1 == "zh_TW") voice = "Mandarin"; // or cantonese ?

#ifdef SDL_SPEECH_PLAYER
	if (mSpeechPlayer)
		mSpeechPlayer->setVoice(voice);
#else
	if (espeak_SetVoiceByName(voice.c_str()) == EE_OK) {
		LOG(LogInfo) << "TTS::setLanguage() - set to " << language_part1 << " (" << voice << ")";
	}
	else {
		LOG(LogError) << "TTS::setLanguage() - Failed with " << language_part1 << " (" << voice << ")";
	}
#endif
#endif
}

void TextToSpeech::say(const std::string text, bool expand, const std::string lang)
{
	if (!m_isAvailable || !m_enabled || text.empty())
		return;

#if WIN32
	std::string language = lang;
	if (language.empty())
		language = SystemConf::getInstance()->get("system.language");
		
	if (language.empty() || language == "en")
		language = "en-US";

	std::string full = "<speak version='1.0' xmlns='http://www.w3.org/2001/10/synthesis' xml:lang='" + language + "'>" + text + "</speak>";
		
	std::unique_lock<std::mutex> lock(mMutex);

	if (!expand)
		mSpeechQueue.clear();

	SpeakItem* item = new SpeakItem();
	item->text = full;
	item->expand = expand;
	mSpeechQueue.push_back(item);

	mEvent.notify_one();

#elif defined(SDL_SPEECH_PLAYER)
	mSpeechPlayer->speak(text, expand);
#elif defined(_ENABLE_TTS_)

	if (expand == false && espeak_IsPlaying() == 1)
		espeak_Cancel();
	
	if (espeak_Synth(text.c_str(),
		text.length() * 4 /* potentially 4 bytes by char */,
		0,
		POS_CHARACTER,
		0,
		espeakCHARS_UTF8,
		NULL,
		NULL) != EE_OK) {
		LOG(LogError) << "TTS::say() - Failed";
	}	
#endif
}
