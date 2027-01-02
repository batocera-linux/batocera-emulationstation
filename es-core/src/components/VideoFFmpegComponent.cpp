#include "components/VideoFFmpegComponent.h"

#include "renderers/Renderer.h"
#include "resources/TextureResource.h"
#include "utils/StringUtil.h"
#include "utils/FileSystemUtil.h"
#include "PowerSaver.h"
#include "Settings.h"
#include <cmath>
#include "ThemeData.h"
#include "AudioManager.h"

#include "ImageIO.h"
#include "FFmpegDecoder.h"

#define MATHPI 3.141592653589793238462643383279502884L

VideoFFmpegComponent::VideoFFmpegComponent(Window* window) : VideoComponent(window),
	mTopLeftCrop(0.0f, 0.0f), mBottomRightCrop(1.0f, 1.0f)
{
	mSaturation = 1.0f;
	mColorShift = 0xFFFFFFFF;
	mLinearSmooth = false;

	mLoops = -1;
	mCurrentLoop = 0;

	mEffect = VideoFFmpegFlags::VideoFFmpegEffect::BUMP;
}

VideoFFmpegComponent::~VideoFFmpegComponent()
{
	stopVideo();
}

Vector2f VideoFFmpegComponent::getSize() const
{
	if (mTargetIsMax && mPadding != Vector4f::Zero())
	{
		auto targetSize = mTargetSize - mPadding.xy() - mPadding.zw();

		if (mSize.x() == targetSize.x())
			return Vector2f(mSize.x() + mPadding.x() + mPadding.z(), mSize.y());
		else if (mSize.y() == targetSize.y())
			return Vector2f(mSize.x(), mSize.y() + mPadding.y() + mPadding.w());
	}

	return GuiComponent::getSize() * (mBottomRightCrop - mTopLeftCrop);
}

void VideoFFmpegComponent::setResize(float width, float height)
{
	if (mSize.x() != 0 && mSize.y() != 0 && !mTargetIsMax && !mTargetIsMin && mTargetSize.x() == width && mTargetSize.y() == height)
		return;

	mTargetSize = Vector2f(width, height);
	mSize = mTargetSize;
	mTargetIsMax = false;
	mTargetIsMin = false;
	mStaticImage.setMaxSize(width, height);
	resize();
}

void VideoFFmpegComponent::setMaxSize(float width, float height)
{
	if (mSize.x() != 0 && mSize.y() != 0 && mTargetIsMax && !mTargetIsMin && mTargetSize.x() == width && mTargetSize.y() == height)
		return;

	mTargetSize = Vector2f(width, height);
	mSize = mTargetSize;
	mTargetIsMax = true;
	mTargetIsMin = false;
	mStaticImage.setMaxSize(width, height);
	resize();
}

void VideoFFmpegComponent::setMinSize(float width, float height)
{
	if (mSize.x() != 0 && mSize.y() != 0 && mTargetIsMin && !mTargetIsMax && mTargetSize.x() == width && mTargetSize.y() == height)
		return;

	mTargetSize = Vector2f(width, height);
	mSize = mTargetSize;
	mTargetIsMax = false;
	mTargetIsMin = true;
	mStaticImage.setMaxSize(width, height);
	resize();
}

void VideoFFmpegComponent::onVideoStarted()
{
	VideoComponent::onVideoStarted();

	// Start the animation once the first decoded frame is ready.
	if (hasStoryBoard("", true) && mConfig.startDelay > 0)
		startStoryboard();

	resize();
}

void VideoFFmpegComponent::crop(float left, float top, float right, float bot)
{
	mTopLeftCrop.x() = Math::clamp(left, 0.0f, 1.0f);
	mTopLeftCrop.y() = Math::clamp(top, 0.0f, 1.0f);
	mBottomRightCrop.x() = 1.0f - Math::clamp(right, 0.0f, 1.0f);
	mBottomRightCrop.y() = 1.0f - Math::clamp(bot, 0.0f, 1.0f);
}

void VideoFFmpegComponent::resize()
{
	if (!mTexture)
		return;

	const Vector2f textureSize((float)mVideoWidth, (float)mVideoHeight);

	if (textureSize == Vector2f::Zero())
		return;

	auto targetSize = mTargetSize - mPadding.xy() - mPadding.zw();

	if (mTargetIsMax)
	{
		crop(0, 0, 0, 0);
		mSize = textureSize;

		Vector2f resizeScale((targetSize.x() / mSize.x()), (targetSize.y() / mSize.y()));

		if (resizeScale.x() < resizeScale.y())
		{
			mSize[0] *= resizeScale.x(); // this will be mTargetSize.x(). We can't exceed it, nor be lower than it.
			mSize[1] = Math::min(mSize[1] * resizeScale.x(), targetSize.y());
		}
		else
		{
			mSize[1] *= resizeScale.y(); // this will be mTargetSize.y(). We can't exceed it.

			mSize[0] = Math::min((mSize[1] / textureSize.y()) * textureSize.x(), targetSize.x());
		}
	}
	else if (mTargetIsMin)
	{
		mSize = textureSize;

		Vector2f resizeScale((targetSize.x() / mSize.x()), (targetSize.y() / mSize.y()));

		if (resizeScale.x() > resizeScale.y())
		{
			mSize[0] *= resizeScale.x();
			mSize[1] *= resizeScale.x();

			float cropPercent = (mSize.y() - targetSize.y()) / (mSize.y() * 2);
			crop(0, cropPercent, 0, cropPercent);
		}
		else
		{
			mSize[0] *= resizeScale.y();
			mSize[1] *= resizeScale.y();

			float cropPercent = (mSize.x() - targetSize.x()) / (mSize.x() * 2);
			crop(cropPercent, 0, cropPercent, 0);
		}
	}
	else
	{
		crop(0, 0, 0, 0);
		// if both components are set, we just stretch
		// if no components are set, we don't resize at all
		mSize = targetSize == Vector2f::Zero() ? textureSize : targetSize;

		// if only one component is set, we resize in a way that maintains aspect ratio
		if (!targetSize.x() && targetSize.y())
		{
			mSize[1] = targetSize.y();
			mSize[0] = (mSize.y() / textureSize.y()) * textureSize.x();
		}
		else if (targetSize.x() && !targetSize.y())
		{
			mSize[1] = (targetSize.x() / textureSize.x()) * textureSize.y();
			mSize[0] = (mSize.y() / textureSize.y()) * textureSize.x();
		}
	}

	mTexture->rasterizeAt((size_t)Math::round(mSize.x()), (size_t)Math::round(mSize.y()));
	onSizeChanged();
}

void VideoFFmpegComponent::onSizeChanged()
{
	GuiComponent::onSizeChanged();
	updateVertices();
}

void VideoFFmpegComponent::onPaddingChanged()
{
	GuiComponent::onPaddingChanged();
	resize();
	updateVertices();
}

void VideoFFmpegComponent::setColorShift(unsigned int color)
{
	mColorShift = color;
}

void VideoFFmpegComponent::updateVertices()
{
	if (!mTexture)
		return;

	auto textureSize = mTexture->getSize();

	Vector2f topLeft = mSize * mTopLeftCrop;
	Vector2f bottomRight = mSize * mBottomRightCrop;

	Vector2f paddingOffset;

	if (mPadding != Vector4f::Zero())
	{
		paddingOffset = mPadding.xy() - (mPadding.xy() + mPadding.zw()) * mOrigin;
		topLeft += paddingOffset;
		bottomRight += paddingOffset;
	}

	const float px = mTexture->isTiled() ? mSize.x() / textureSize.x() : 1.0f;
	const float py = mTexture->isTiled() ? mSize.y() / textureSize.y() : 1.0f;

	const unsigned int color = Renderer::convertColor(mColorShift);

	mVertices[0] =
	{
		{ topLeft.x(), topLeft.y() },
		{ mTopLeftCrop.x(), 1.0f - mBottomRightCrop.y() },
		color
	};

	mVertices[1] =
	{
		{ topLeft.x(), bottomRight.y() },
		{ mTopLeftCrop.x(), py - mTopLeftCrop.y() },
		color
	};

	mVertices[2] =
	{
		{ bottomRight.x(), topLeft.y() },
		{ mBottomRightCrop.x() * px, 1.0f - mBottomRightCrop.y() },
		color
	};

	mVertices[3] =
	{
		{ bottomRight.x(), bottomRight.y() },
		{ mBottomRightCrop.x() * px, py - mTopLeftCrop.y() },
		color
	};

	// Fix vertices for min Target
	if (mTargetIsMin)
	{
		auto targetSize = mTargetSize - mPadding.xy() - mPadding.zw();
		Vector2f targetSizePos = (mSize - targetSize) * mOrigin + paddingOffset;

		float x = targetSizePos.x();
		float y = targetSizePos.y();
		float r = x + targetSize.x();
		float b = y + targetSize.y();

		mVertices[0].pos[0] = x;
		mVertices[0].pos[1] = y;

		mVertices[1].pos[0] = x;
		mVertices[1].pos[1] = b;

		mVertices[2].pos[0] = r;
		mVertices[2].pos[1] = y;

		mVertices[3].pos[0] = r;
		mVertices[3].pos[1] = b;
	}

	updateColors();
	updateRoundCorners();
}

void VideoFFmpegComponent::updateColors()
{
	float t = mFadeIn;
	if (mFadeIn < 1.0)
	{
		t = 1.0 - mFadeIn;
		t -= 1; // cubic ease in
		t = Math::lerp(0, 1, t * t * t + 1);
		t = 1.0 - t;
	}

	float opacity = (getOpacity() / 255.0f) * t;

	if (hasStoryBoard() && currentStoryBoardHasProperty("opacity") && isStoryBoardRunning())
		opacity = (getOpacity() / 255.0f);

	unsigned int color = Renderer::convertColor(mColorShift & 0xFFFFFF00 | (unsigned char)((mColorShift & 0xFF) * opacity));

	mVertices[0].col = color;
	mVertices[1].col = color;
	mVertices[2].col = color;
	mVertices[3].col = color;
}

void VideoFFmpegComponent::setRoundCorners(float value)
{
	if (mRoundCorners == value)
		return;

	VideoComponent::setRoundCorners(value);
	updateRoundCorners();
}

void VideoFFmpegComponent::updateRoundCorners()
{
	if (mRoundCorners == 0 || Renderer::shaderSupportsCornerSize(mCustomShader.path))
	{
		mRoundCornerStencil.clear();
		return;
	}

	float x = 0;
	float y = 0;
	float size_x = mSize.x();
	float size_y = mSize.y();

	if (mTargetIsMin || mRoundCorners < 0)
	{
		Vector2f targetSizePos = (mTargetSize - mSize) * mOrigin * -1;

		x = targetSizePos.x();
		y = targetSizePos.y();
		size_x = mTargetSize.x();
		size_y = mTargetSize.y();
	}

	float radius = abs(mRoundCorners) < 1 ? Math::max(size_x, size_y) * abs(mRoundCorners) : abs(mRoundCorners);
	mRoundCornerStencil = Renderer::createRoundRect(x, y, size_x, size_y, radius);
}

void VideoFFmpegComponent::render(const Transform4x4f& parentTrans)
{
	if (!isShowing() || !isVisible())
		return;

	VideoComponent::render(parentTrans);

	bool initFromPixels = true;

	if (!mIsPlaying || !mFrameBuffer)
	{
		// Keep the last texture visible while the same clip is paused or hidden.
		if (mTexture != nullptr && !mVideoPath.empty() && mPlayingVideoPath == mVideoPath && mTexture->isLoaded())
			initFromPixels = false;
		else
			return;
	}

	float t = mFadeIn;
	if (mFadeIn < 1.0)
	{
		t = 1.0 - mFadeIn;
		t -= 1; // cubic ease in
		t = Math::lerp(0, 1, t*t*t + 1);
		t = 1.0 - t;
	}

	if (t == 0.0)
		return;

	Transform4x4f trans = parentTrans * getTransform();

	if (mRotation == 0 && !mTargetIsMin)
	{
		auto rect = Renderer::getScreenRect(trans, mSize);
		if (!Renderer::isVisibleOnScreen(rect))
			return;
	}

	// Build a texture for the video frame
	if (initFromPixels)
	{
		auto& surface = mFrameBuffer->surfaces[mFrameBuffer->frontIndex.load()];
		if (surface.hasFrame)
		{
			if (mTexture == nullptr)
			{
				mTexture = TextureResource::get("", false, mLinearSmooth);

				resize();
				trans = parentTrans * getTransform();
			}

			std::lock_guard<std::mutex> lock(surface.mutex);
			mTexture->updateFromExternalPixels(surface.pixels.get(), mFrameBuffer->size.width, mFrameBuffer->size.height);
			surface.hasFrame = false;
		}
	}

	if (mTexture == nullptr)
		return;

	updateColors();

	bool isDefaultEffectDisabled = hasStoryBoard() && currentStoryBoardHasProperty("scale") && isStoryBoardRunning();

	if (mEffect == VideoFFmpegFlags::VideoFFmpegEffect::SIZE && mFadeIn > 0.0 && mFadeIn < 1.0 && mConfig.startDelay > 0 && !isDefaultEffectDisabled)
	{
		float bump = Math::easeOutCubic(mFadeIn);

		auto scale = mScale;
		mScale = mScale * bump;
		mTransformDirty = true;
		trans = parentTrans * getTransform();
		mScale = scale;
		mTransformDirty = true;
	}
	else if (mEffect == VideoFFmpegFlags::VideoFFmpegEffect::BUMP && mFadeIn > 0.0 && mFadeIn < 1.0 && mConfig.startDelay > 0 && !isDefaultEffectDisabled)
	{
		float bump = sin((MATHPI / 2.0) * mFadeIn) + sin(MATHPI * mFadeIn) / 2.0;

		auto scale = mScale;
		mScale = mScale * bump;
		mTransformDirty = true;
		trans = parentTrans * getTransform();
		mScale = scale;
		mTransformDirty = true;
	}

	if (mTexture->bind())
	{
		Renderer::setMatrix(trans);

		beginCustomClipRect();

		Vector2f targetSizePos = (mTargetSize - mSize) * mOrigin * -1;

		mVertices->saturation = mSaturation;
		mVertices->customShader = mCustomShader.path.empty() ? nullptr : &mCustomShader;

		if (mRoundCorners != 0 && mRoundCornerStencil.size() > 0)
		{
			Renderer::setStencil(mRoundCornerStencil.data(), mRoundCornerStencil.size());
			Renderer::drawTriangleStrips(&mVertices[0], 4);
			Renderer::disableStencil();
		}
		else
		{
			mVertices->cornerRadius = abs(mRoundCorners) < 1 ? Math::max(mSize.x(), mSize.y()) * abs(mRoundCorners) : abs(mRoundCorners);
			Renderer::drawTriangleStrips(&mVertices[0], 4);
		}

		endCustomClipRect();

		Renderer::bindTexture(0);
	}
}

void VideoFFmpegComponent::handleLooping()
{
	if (!mIsPlaying || !mDecoder || !mDecoder->hasEnded()) return;

	if (mLoops >= 0)
	{
		mCurrentLoop++;
		if (mCurrentLoop > mLoops)
		{
			stopVideo();

			mFadeIn = 0.0;
			mPlayingVideoPath = "";
			mVideoPath = "";
			return;
		}
	}

	if (mPlaylist != nullptr)
	{
		auto nextVideo = mPlaylist->getNextItem();
		if (!nextVideo.empty())
		{
			stopVideo();
			setVideo(nextVideo);
			return;
		}
		else
			mPlaylist = nullptr;
	}

	if (mVideoEnded != nullptr)
	{
		bool cont = mVideoEnded();
		if (!cont)
		{
			stopVideo();
			return;
		}
	}

	if (!mDecoder || !mFrameBuffer) return;
	const bool hadAudio = mDecoder->hasAudioTrack();
	mDecoder.reset();
	const bool wasEnabled = mAudioRequested;
	openDecoder();
	if (wasEnabled != mAudioRequested)
		AudioManager::setVideoPlaying(mAudioRequested && hadAudio);
	mDecoder->setOutput(*mFrameBuffer);
}

VideoTextureSize VideoFFmpegComponent::calculateTextureSize()
{
	const VideoTextureSize native{mVideoWidth, mVideoHeight};
	if (mVideoWidth > 1 && Settings::getInstance()->getBool("OptimizeVideo"))
	{
		// Avoid videos bigger than resolution
		Vector2f maxSize(Renderer::getScreenWidth(), Renderer::getScreenHeight());

		if (!mTargetSize.empty() && (mTargetSize.x() < maxSize.x() || mTargetSize.y() < maxSize.y()))
			maxSize = mTargetSize;

		// If video is bigger than display, request a smaller output surface
		auto sz = ImageIO::adjustPictureSize(Vector2i(mVideoWidth, mVideoHeight), Vector2i(maxSize.x(), maxSize.y()), mTargetIsMin);
		if (sz.x() < mVideoWidth || sz.y() < mVideoHeight)
		{
			mVideoWidth = sz.x();
			mVideoHeight = sz.y();
			// Round only the texture size so the theme layout and cropping stay unchanged.
			VideoTextureSize requested{mVideoWidth, mVideoHeight};
			auto even = requested.evenFit(native.width, native.height);
			if (even.isValid())
				return even;
			return requested;
		}
	}
	return native;
}

bool VideoFFmpegComponent::shouldPlayAudio()
{
	return getPlayAudio() && (mScreensaverMode ? !Settings::getInstance()->getBool("ScreenSaverVideoMute")
		: Settings::getInstance()->getBool("VideoAudio"));
}

void VideoFFmpegComponent::openDecoder()
{
	AudioManager::updateVideoVolume();
	mAudioRequested = shouldPlayAudio();
	FFmpegDecoder::Options options;
	options.enableAudio = mAudioRequested;
	options.skipIntro = mPlaylist && mConfig.startDelay == 0 && !mConfig.showSnapshotDelay && !mConfig.showSnapshotNoVideo;
	options.allowAudioOnly = !mScreensaverMode && Utils::FileSystem::isAudio(mPlayingVideoPath);
	mDecoder = std::make_unique<FFmpegDecoder>(mPlayingVideoPath, options);
}

void VideoFFmpegComponent::startVideo()
{
	if (mIsPlaying || mDecoder) return;
	if (mVideoPath.empty())
	{
		stopVideo();
		return;
	}

	mTexture = nullptr;
	mCurrentLoop = 0;
	mVideoWidth = mVideoHeight = 0;
	mPlayingVideoPath = mVideoPath;
	PowerSaver::pause();
	openDecoder();
}

void VideoFFmpegComponent::stopVideo()
{
	mIsPlaying = false;
	mIsWaitingForVideoToStart = false;
	mStartDelayed = false;
	if (!mDecoder) return;
	mDecoder.reset();
	mFrameBuffer.reset();
	if (!mPaused) PowerSaver::resume();
	mPaused = false;
	if (mIsTopWindow) mTexture = nullptr;
	AudioManager::setVideoPlaying(false);
}

void VideoFFmpegComponent::applyTheme(const std::shared_ptr<ThemeData>& theme, const std::string& view, const std::string& element, unsigned int properties)
{
	using namespace ThemeFlags;

	const ThemeData::ThemeElement* elem = theme->getElement(view, element, "video");
	if (!elem)
		return;

	if (elem && elem->has("effect"))
	{
		if (!(elem->get<std::string>("effect").compare("slideRight")))
			mEffect = VideoFFmpegFlags::VideoFFmpegEffect::SLIDERIGHT;
		else if (!(elem->get<std::string>("effect").compare("size")))
			mEffect = VideoFFmpegFlags::VideoFFmpegEffect::SIZE;
		else if (!(elem->get<std::string>("effect").compare("bump")))
			mEffect = VideoFFmpegFlags::VideoFFmpegEffect::BUMP;
		else
			mEffect = VideoFFmpegFlags::VideoFFmpegEffect::NONE;

		mConfig.scaleSnapshot = (mEffect != VideoFFmpegFlags::VideoFFmpegEffect::NONE);
	}

	if (elem && elem->has("roundCorners"))
		setRoundCorners(elem->get<float>("roundCorners"));

	if (properties & COLOR)
	{
		if (elem && elem->has("color"))
			setColorShift(elem->get<unsigned int>("color"));

		if (elem->has("linearSmooth"))
			mLinearSmooth = elem->get<bool>("linearSmooth");

		if (elem->has("saturation"))
			setSaturation(Math::clamp(elem->get<float>("saturation"), 0.0f, 1.0f));

		if (ThemeData::parseCustomShader(elem, &mCustomShader))
			updateRoundCorners();

		mStaticImage.setCustomShader(mCustomShader);
	}

	if (elem && elem->has("loops"))
		mLoops = (int)elem->get<float>("loops");
	else
		mLoops = -1;

	VideoComponent::applyTheme(theme, view, element, properties);
}

void VideoFFmpegComponent::handlePlaybackFailure()
{
	stopVideo();
	mVideoPath.clear();
	if (mVideoEnded)
		mVideoEnded();
}

void VideoFFmpegComponent::update(int deltaTime)
{
	if (mDecoder)
	{
		if (mDecoder->hasFailed())
		{
			handlePlaybackFailure();
		}
		else if (!mFrameBuffer && mDecoder->isProbed())
		{
			if (mDecoder->isAudioEnabled())
				AudioManager::setVideoPlaying(true);
			mVideoWidth = mDecoder->sourceWidth();
			mVideoHeight = mDecoder->sourceHeight();
			const auto textureSize = calculateTextureSize();
			if (!textureSize.isValid())
			{
				handlePlaybackFailure();
			}
			else
			{
				mFrameBuffer = std::make_unique<VideoFrameBuffer>(textureSize);
				resize();
				mDecoder->setOutput(*mFrameBuffer);
			}
		}
		else if (mIsWaitingForVideoToStart && mDecoder->isReady())
			onVideoStarted();
	}

	if (mConfig.showSnapshotNoVideo || mConfig.showSnapshotDelay)
		mStaticImage.update(deltaTime);

	VideoComponent::update(deltaTime);
}

void VideoFFmpegComponent::onShow()
{
	VideoComponent::onShow();
	mStaticImage.onShow();

	if (hasStoryBoard("", true) && mConfig.startDelay > 0)
		pauseStoryboard();
}

ThemeData::ThemeElement::Property VideoFFmpegComponent::getProperty(const std::string name)
{
	Vector2f scale = getParent() ? getParent()->getSize() : Vector2f((float)Renderer::getScreenWidth(), (float)Renderer::getScreenHeight());

	if (Utils::String::startsWith(name, "shader."))
	{
		auto prop = name.substr(7);

		auto it = mCustomShader.parameters.find(prop);
		if (it != mCustomShader.parameters.cend())
			return Utils::String::toFloat(it->second);

		return 0.0f;
	}

	if (name == "size" || name == "maxSize" || name == "minSize")
		return mSize / scale;

	if (name == "color")
		return mColorShift;

	if (name == "roundCorners")
		return mRoundCorners;

	if (name == "saturation")
		return mSaturation;

	return VideoComponent::getProperty(name);
}

void VideoFFmpegComponent::setProperty(const std::string name, const ThemeData::ThemeElement::Property& value)
{
	Vector2f scale = getParent() ? getParent()->getSize() : Vector2f((float)Renderer::getScreenWidth(), (float)Renderer::getScreenHeight());

	if (value.type == ThemeData::ThemeElement::Property::PropertyType::Pair && (name == "maxSize" || name == "minSize"))
	{
		mSourceBounds.zw() = value.v;
		mTargetSize = Vector2f(value.v.x() * scale.x(), value.v.y() * scale.y());
		resize();
	}
	else if (value.type == ThemeData::ThemeElement::Property::PropertyType::Int && name == "color")
		setColorShift(value.i);
	else if (value.type == ThemeData::ThemeElement::Property::PropertyType::Float && name == "roundCorners")
		setRoundCorners(value.f);
	else if (value.type == ThemeData::ThemeElement::Property::PropertyType::Float && name == "saturation")
		setSaturation(value.f);
	else if (value.type == ThemeData::ThemeElement::Property::PropertyType::Float && Utils::String::startsWith(name, "shader."))
	{
		auto prop = name.substr(7);

		auto it = mCustomShader.parameters.find(prop);
		if (it != mCustomShader.parameters.cend())
			mCustomShader.parameters[prop] = std::to_string(value.f);
	}
	else
		VideoComponent::setProperty(name, value);
}

void VideoFFmpegComponent::pauseVideo()
{
	if (mPaused) return;
	if (!mDecoder || !mIsPlaying)
	{
		stopVideo();
		return;
	}
	mDecoder->setPaused(true);
	mPaused = true;
	mIsPlaying = false;
	PowerSaver::resume();
	AudioManager::setVideoPlaying(false);
}

void VideoFFmpegComponent::resumeVideo()
{
	if (!mPaused || mPlayingVideoPath != mVideoPath)
	{
		stopVideo();
		startVideoWithDelay();
		return;
	}
	mPaused = false;
	mIsPlaying = true;
	mDecoder->setPaused(false);
	PowerSaver::pause();
	if (mDecoder->isAudioEnabled())
		AudioManager::setVideoPlaying(true);
}

bool VideoFFmpegComponent::isPaused()
{
	return mPaused;
}

void VideoFFmpegComponent::setSaturation(float saturation)
{
	mSaturation = saturation;
}
