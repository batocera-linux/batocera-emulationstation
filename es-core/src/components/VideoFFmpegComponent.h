#pragma once
#ifndef ES_CORE_COMPONENTS_VIDEO_FFMPEG_COMPONENT_H
#define ES_CORE_COMPONENTS_VIDEO_FFMPEG_COMPONENT_H

#include "VideoComponent.h"
#include "ThemeData.h"
#include "renderers/Renderer.h"
#include <memory>

class FFmpegDecoder;
struct VideoFrameBuffer;
struct VideoTextureSize;

namespace VideoFFmpegFlags
{
	enum VideoFFmpegEffect
	{
		NONE,
		BUMP,
		SIZE,
		SLIDERIGHT
	};
}

class VideoFFmpegComponent : public VideoComponent
{
public:
	VideoFFmpegComponent(Window* window);
	~VideoFFmpegComponent() override;

	void render(const Transform4x4f& parentTrans) override;

	// Resize the video to fit this size. If one axis is zero, scale that axis to maintain aspect ratio.
	// If both are non-zero, potentially break the aspect ratio. If both are zero, no resizing.
	// Can be set before or after a video is loaded.
	// setMaxSize() and setResize() are mutually exclusive.
	void setResize(float width, float height) override;

	// Resize the video to be as large as possible but fit within a box of this size.
	// Can be set before or after a video is loaded.
	// Never breaks the aspect ratio. setMaxSize() and setResize() are mutually exclusive.
	void setMaxSize(float width, float height) override;
	void setMinSize(float width, float height) override;

	void applyTheme(const std::shared_ptr<ThemeData>& theme, const std::string& view, const std::string& element, unsigned int properties) override;
	void update(int deltaTime) override;

	void setColorShift(unsigned int color);

	void onShow() override;

	ThemeData::ThemeElement::Property getProperty(const std::string name) override;
	void setProperty(const std::string name, const ThemeData::ThemeElement::Property& value) override;

	void setEffect(VideoFFmpegFlags::VideoFFmpegEffect effect)
	{
		mEffect = effect;
	}

	bool getLinearSmooth() const
	{
		return mLinearSmooth;
	}

	void setLinearSmooth(bool value = true)
	{
		mLinearSmooth = value;
	}

	void setSaturation(float saturation);

	void setRoundCorners(float value) override;
	void onSizeChanged() override;
	void onPaddingChanged() override;

	Vector2f getSize() const override;

private:
	// Calculates the correct mSize from our resizing information (set by setResize/setMaxSize).
	// Used internally whenever the resizing parameters or texture change.
	void resize();
	void startVideo() override;
	void stopVideo() override;

	void pauseVideo() override;
	void resumeVideo() override;
	bool isPaused() override;

	void handleLooping() override;

	void onVideoStarted() override;

	VideoTextureSize calculateTextureSize();
	bool shouldPlayAudio();
	void openDecoder();
	void handlePlaybackFailure();

	bool mAudioRequested = false;
	std::unique_ptr<VideoFrameBuffer> mFrameBuffer;
	std::unique_ptr<FFmpegDecoder> mDecoder;
	bool mPaused = false;

	void crop(float left, float top, float right, float bot);

	std::shared_ptr<TextureResource> mTexture;

	Renderer::ShaderInfo mCustomShader;

	VideoFFmpegFlags::VideoFFmpegEffect mEffect;

	unsigned int mColorShift;

	int mCurrentLoop;
	int mLoops;

	bool mLinearSmooth;
	float mSaturation;

	void updateVertices();
	void updateColors();
	void updateRoundCorners();

	Renderer::Vertex mVertices[4];
	std::vector<Renderer::Vertex> mRoundCornerStencil;

	Vector2f mTopLeftCrop;
	Vector2f mBottomRightCrop;
};

#endif // ES_CORE_COMPONENTS_VIDEO_FFMPEG_COMPONENT_H
