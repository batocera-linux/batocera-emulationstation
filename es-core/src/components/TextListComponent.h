#pragma once
#ifndef ES_APP_COMPONENTS_TEXT_LIST_COMPONENT_H
#define ES_APP_COMPONENTS_TEXT_LIST_COMPONENT_H

#include "components/IList.h"
#include "math/Misc.h"
#include "utils/StringUtil.h"
#include "Log.h"
#include "Sound.h"
#include <memory>
#include <cmath>
#include <SDL_timer.h>
#include "components/ScrollbarComponent.h"
#include "Settings.h"
#include "Window.h"
#include "InputManager.h"
#include "utils/Delegate.h"
#include "CarouselComponent.h"
#include "BindingManager.h"
#include "ThemeData.h"
#include "components/ListGrouping.h"
#include "components/TextComponent.h"

#define HOLD_TIME 1000

// Inertial scrolling (mouse / touch). Times in milliseconds
#define TEXTLIST_INERTIA_TIME_CONSTANT	300.0f	// higher = longer glide (distance and duration)
#define TEXTLIST_INERTIA_MIN_DURATION	250
#define TEXTLIST_INERTIA_MAX_DURATION	1200
#define TEXTLIST_INERTIA_MIN_VELOCITY	0.3f	// pixels per ms : below this, no glide
#define TEXTLIST_INERTIA_MAX_PAGES		4.0f	// longest possible glide, in list heights
#define TEXTLIST_VELOCITY_WINDOW		100		// only the last moves give the release speed
#define TEXTLIST_DRAG_THRESHOLD			10		// pixels : above this, it's a drag and not a click

class TextCache;

struct TextListData
{
	unsigned int colorId;
	std::shared_ptr<TextCache> textCache;
	std::shared_ptr<GuiComponent> itemTemplate;
	int sourceIndex = 0;		// original insertion order (restored when ungrouping)
};

// Group of consecutive entries sharing the same property value (see setGroupBy)
struct TextListGroup
{
	std::string label;
	int count = 0;
	float y = 0;				// top of the header (before camera)
	std::shared_ptr<GuiComponent> component;
};

template <typename T>
struct is_textlist_bindable : std::is_base_of<IBindable, std::remove_pointer_t<T>> {};

//A graphical list. Supports multiple colors for rows and scrolling.
template <typename T>
class TextListComponent : public IList<TextListData, T>
{
protected:
	using IList<TextListData, T>::mEntries;
	using IList<TextListData, T>::listUpdate;
	using IList<TextListData, T>::listInput;
	using IList<TextListData, T>::listRenderTitleOverlay;
	using IList<TextListData, T>::getTransform;
	using IList<TextListData, T>::mSize;
	using IList<TextListData, T>::mCursor;
	using IList<TextListData, T>::mIsMouseOver;
	using IList<TextListData, T>::mScrollVelocity;
	using IList<TextListData, T>::mWindow;
	using IList<TextListData, T>::Entry;

public:
	using IList<TextListData, T>::size;
	using IList<TextListData, T>::getSize;
	using IList<TextListData, T>::getChild;
	using IList<TextListData, T>::getChildCount;
	using IList<TextListData, T>::isScrolling;
	using IList<TextListData, T>::stopScrolling;
	using IList<TextListData, T>::setOpacity;
	using IList<TextListData, T>::getOpacity;
	using IList<TextListData, T>::onShow;
	using IList<TextListData, T>::onHide;
	using IList<TextListData, T>::isShowing;
	
	TextListComponent(Window* window);

	bool input(InputConfig* config, Input input) override;
	void update(int deltaTime) override;
	void render(const Transform4x4f& parentTrans) override;
	void applyTheme(const std::shared_ptr<ThemeData>& theme, const std::string& view, const std::string& element, unsigned int properties) override;
	
	void onShow() override;
	void onHide() override;
	void setOpacity(unsigned char opacity) override;

	void add(const std::string& name, const T& obj, unsigned int colorId);

	enum Alignment
	{
		ALIGN_LEFT,
		ALIGN_CENTER,
		ALIGN_RIGHT
	};

	std::string getThemeTypeName() override { return "textlist"; }

	inline void setAlignment(Alignment align) { mAlignment = align; }

	inline void setCursorChangedCallback(const std::function<void(CursorState state)>& func) { mCursorChangedCallback = func; }

	inline void setFont(const std::shared_ptr<Font>& font)
	{
		mFont = font;
		for (auto it = mEntries.begin(); it != mEntries.end(); it++)
			it->data.textCache.reset();
	}

	inline void setUppercase(bool uppercase)
	{
		mUppercase = uppercase;
		for (auto it = mEntries.begin(); it != mEntries.end(); it++)
			it->data.textCache.reset();
	}

	inline void setSelectorHeight(float selectorScale) { mSelectorHeight = selectorScale; }
	inline void setSelectorOffsetY(float selectorOffsetY) { mSelectorOffsetY = selectorOffsetY; }
	inline void setSelectorColor(unsigned int color) { mSelectorColor = color; }
	inline void setSelectorColorEnd(unsigned int color) { mSelectorColorEnd = color; }
	inline void setSelectorColorGradientHorizontal(bool horizontal) { mSelectorColorGradientHorizontal = horizontal; }
	inline void setSelectedColor(unsigned int color) { mSelectedColor = color; }
	inline void setColor(unsigned int id, unsigned int color) { mColors[id] = color; }
	inline void setLineSpacing(float lineSpacing) { mLineSpacing = lineSpacing; }
	inline void setBonusTextColor(unsigned int color) { mBonusColor = color; mHasBonusColor = true; }
	inline void setBonusSelectedTextColor(unsigned int color) { mBonusSelectedColor = color; mHasBonusSelectedColor = true; }

	void onSizeChanged() override;

	void resetLastCursor() { mLastCursor = -1; }
	int getLastCursor() { return toSourceIndex(mLastCursor); }

	// Cursor indexes and object lists are expressed in insertion order, whatever the displayed order
	int getCursorIndex() override { ensureLayout(); return toSourceIndex(mCursor); }
	void setCursorIndex(int index, bool force = false) override;
	std::vector<T> getObjects() override;
	void clear() override;
	bool remove(const T& obj);

	// Groups entries according to IBindable::getProperty(property). Empty = no groups. "=expr" = binding expression.
	// sortByLabel=true: groups in alphabetical order; false: groups in order of first appearance.
	void setGroupBy(const std::string& property, bool sortByLabel = true)
	{
		if (mGroupBy == property && mGroupSortByLabel == sortByLabel)
			return;

		mGroupBy = property;
		mGroupSortByLabel = sortByLabel;
		invalidateLayout();
	}

	const std::string& getGroupBy() const { return mGroupBy; }

	// Sorts entries (within each group if groups are active). Empty = insertion order.
	void setSortBy(const std::string& property, bool descending = false)
	{
		if (mSortBy == property && mSortDescending == descending)
			return;

		mSortBy = property;
		mSortDescending = descending;
		invalidateLayout();
	}

	const std::string& getSortBy() const { return mSortBy; }

	// Groups always placed at the start / at the end, in the given order (case-insensitive)
	void setGroupsAtStart(const std::vector<std::string>& labels) { if (mGroupsAtStart != labels) { mGroupsAtStart = labels; invalidateLayout(); } }
	const std::vector<std::string>& getGroupsAtStart() const { return mGroupsAtStart; }

	void setGroupsAtEnd(const std::vector<std::string>& labels) { if (mGroupsAtEnd != labels) { mGroupsAtEnd = labels; invalidateLayout(); } }
	const std::vector<std::string>& getGroupsAtEnd() const { return mGroupsAtEnd; }

	virtual bool onMouseClick(int button, bool pressed, int x, int y) override;
	virtual void onMouseMove(int x, int y) override;
	virtual bool onMouseWheel(int delta) override;
	virtual bool hitTest(int x, int y, Transform4x4f& parentTransform, std::vector<GuiComponent*>* pResult = nullptr) override;

	Delegate<ILongMouseClickEvent> longMouseClick;

protected:
	virtual void onScroll(int /*amt*/) { if (!mScrollSound.empty()) Sound::get(mScrollSound)->play(); }
	virtual void onCursorChanged(const CursorState& state);

private:
	void  updateCameraOffset();
	void getRowRange(float rowHeight, int& first, int& end) const;
	float getRowHeight() const;
	float getTotalRowHeight() const;
	float getRowTop(int index) const;

	inline bool hasGroups() const { return !mGroupBy.empty(); }
	void invalidateLayout();
	void ensureLayout();
	bool arrangeEntries(std::vector<std::string>& groupKeys);
	void ensureGroupComponent(TextListGroup& group);
	int toSourceIndex(int index) const;

	std::string mGroupBy;
	std::string mSortBy;
	bool mSortDescending = false;
	bool mGroupSortByLabel = true;
	std::vector<std::string> mGroupsAtStart;
	std::vector<std::string> mGroupsAtEnd;
	float mGroupHeaderHeight = 0;		// px, 0 = same as a row
	float mGroupSpacing = 0;			// px between the end of a group and the next header

	std::vector<TextListGroup> mGroups;
	std::vector<float> mRowTop;			// only filled when groups are active
	float mGroupedHeight = 0;
	float mLayoutRowHeight = 0;
	int mLayoutCount = 0;
	int mNextSourceIndex = 0;
	bool mLayoutDirty = true;
	bool mEntriesReordered = false;

	std::shared_ptr<ThemeData> mThemeData;
	std::string mViewName;
	ThemeData::ThemeElement		mGroupTemplate;

	ThemeData::ThemeElement		mItemTemplate;

	int mMarqueeOffset;
	int mMarqueeOffset2;
	int mMarqueeTime;

	int mLineCount;

	int mLastCursor;
	CursorState mLastCursorState;

	Alignment mAlignment;
	float mHorizontalMargin;

	std::function<void(CursorState state)> mCursorChangedCallback;

	std::shared_ptr<Font> mFont;
	bool mUppercase;
	float mLineSpacing;
	float mSelectorHeight;
	float mSelectorOffsetY;
	unsigned int mSelectorColor;
	unsigned int mSelectorColorEnd;
	bool mSelectorColorGradientHorizontal = true;
	unsigned int mSelectedColor;

	unsigned int mBonusColor;
	bool mHasBonusColor = false;
	unsigned int mBonusSelectedColor;
	bool mHasBonusSelectedColor = false;

	std::string mScrollSound;
	static const unsigned int COLOR_ID_COUNT = 2;
	unsigned int mColors[COLOR_ID_COUNT];

	unsigned int mGlowColor;
	unsigned int mGlowSize;
	Vector2f	 mGlowOffset;

	ImageComponent mSelectorImage;

	ScrollbarComponent mScrollbar;
	float mCameraOffset;

	int		  mHotRow;
	int		  mPressedRow;
	Vector2i  mPressedPoint;
	int		  mTimeHoldingButton;

	// Inertial scrolling
	void	updateGlide(int deltaTime);
	float	getReleaseVelocity();
	void	startGlide(float velocity);

	std::vector<std::pair<unsigned int, float>> mDragSamples; // (ticks, move)
	unsigned int	mPressedTicks = 0;
	float	mDragDistance = 0;
	bool	mGliding = false;
	float	mGlideStart = 0;
	float	mGlideDistance = 0;
	float	mGlideCamera = 0;
	int		mGlideElapsed = 0;
	int		mGlideDuration = 0;

	// Handle pointer types derived from IBindable
	template <typename U = T>
	typename std::enable_if<is_textlist_bindable<U>::value, IBindable*>::type
		getBindable(const typename IList<TextListData, T>::Entry& entry)
	{
		IBindable* bindingPtr = static_cast<IBindable*>(entry.object);
		return bindingPtr;
	}

	// Handle other types
	template <typename U = T>
	typename std::enable_if<!is_textlist_bindable<U>::value, IBindable*>::type
		getBindable(const typename IList<TextListData, T>::Entry& entry)
	{
		return nullptr;
	}

};

template <typename T>
TextListComponent<T>::TextListComponent(Window* window) :
	IList<TextListData, T>(window), mSelectorImage(window), mScrollbar(window)
{
	mCameraOffset = 0;
	mLineCount = -1;
	mMarqueeOffset = 0;
	mMarqueeOffset2 = 0;
	mMarqueeTime = 0;
	mLastCursor = -1;
	mLastCursorState = CursorState::CURSOR_STOPPED;

	mHorizontalMargin = 0;
	mAlignment = ALIGN_CENTER;

	mFont = Font::get(FONT_SIZE_MEDIUM);
	mUppercase = false;
	mLineSpacing = 1.5f;
	mSelectorHeight = mFont->getSize() * 1.5f;
	mSelectorOffsetY = 0;
	mSelectorColor = 0x000000FF;
	mSelectorColorEnd = 0x000000FF;
	mSelectorColorGradientHorizontal = true;
	mSelectedColor = 0;
	mColors[0] = 0x0000FFFF;
	mColors[1] = 0x00FF00FF;

	mGlowColor = 0;
	mGlowSize = 2;
	mGlowOffset = Vector2f::Zero();

	mTimeHoldingButton = -1;
	mHotRow = -1;
	mPressedRow = -1;
	mPressedPoint = Vector2i(-1, -1);
}

template <typename T>
void TextListComponent<T>::render(const Transform4x4f& parentTrans)
{
	Transform4x4f trans = parentTrans * getTransform();

	std::shared_ptr<Font>& font = mFont;

	if (size() == 0)
		return;

	auto rect = Renderer::getScreenRect(trans, mSize);
	if (!Renderer::isVisibleOnScreen(rect))
		return;

	ensureLayout();

	if (Settings::DebugMouse() && mIsMouseOver)
	{
		Renderer::setMatrix(trans);
		Renderer::drawRect(0.0f, 0.0f, mSize.x(), mSize.y(), 0xFF000033, 0xFF000033);
	}

	float opacity = getOpacity() / 255.0;
	
	float entrySize = getRowHeight();
	int startEntry, lastEntry;
	getRowRange(entrySize, startEntry, lastEntry);

	// Visit old templates too so they still receive onHide().
	int loopStart = mItemTemplate.type.empty() ? startEntry : 0;
	int loopEnd = mItemTemplate.type.empty() ? lastEntry : (int)mEntries.size();

	Renderer::pushClipRect(rect);

	// Group headers
	for (auto& group : mGroups)
	{
		const float top = group.y - mCameraOffset;
		const float height = mGroupHeaderHeight > 0 ? mGroupHeaderHeight : entrySize;
		if (top + height < 0 || top > mSize.y())
			continue;

		ensureGroupComponent(group);
		group.component->setPosition(0.0f, top);
		group.component->render(trans);
	}

	for (int i = loopStart; i < loopEnd; i++) // mEntries.size()
	{
		typename IList<TextListData, T>::Entry& entry = mEntries.at((unsigned int)i);

		if (i < startEntry || i >= lastEntry)
		{
			if (entry.data.itemTemplate)
			{
				if (entry.data.itemTemplate->isShowing())
					entry.data.itemTemplate->onHide();

				if (entry.data.itemTemplate->isVisible())
					entry.data.itemTemplate->setVisible(false);
			}

			continue;
		}

		const float y = getRowTop(i) - mCameraOffset;

		if (!entry.data.itemTemplate && !mItemTemplate.type.empty())
		{
			auto bindable = getBindable(entry);
			if (bindable != nullptr)
			{
				CarouselItemTemplate* templ = new CarouselItemTemplate(entry.name, mWindow);
				templ->setScaleOrigin(0.0f);
				templ->setSize(mSize.x(), entrySize);
				templ->isShowing() = isShowing();
				templ->setAmbientOpacity(getOpacity());
				templ->loadTemplatedChildren(&mItemTemplate);
				templ->updateBindings(bindable);

				entry.data.itemTemplate = std::shared_ptr<GuiComponent>(templ);

				if (mCursor == i && (entry.data.itemTemplate->selectStoryboard("activate") || entry.data.itemTemplate->selectStoryboard()))
				{
					entry.data.itemTemplate->startStoryboard();
					entry.data.itemTemplate->update(0);
				}
			}
		}
		
		if (entry.data.itemTemplate)
		{
			if (!entry.data.itemTemplate->isVisible())
				entry.data.itemTemplate->setVisible(true);

			if (isShowing() && !entry.data.itemTemplate->isShowing())
				entry.data.itemTemplate->onShow();

			entry.data.itemTemplate->setPosition(0.0f, y);
			entry.data.itemTemplate->render(trans);
		}
		else
		{
			unsigned int color;
			if (mCursor == i && mSelectedColor)
				color = mSelectedColor;
			else
				color = mColors[entry.data.colorId];

			if (!entry.data.textCache)
				entry.data.textCache = std::unique_ptr<TextCache>(font->buildTextCache(mUppercase ? Utils::String::toUpper(entry.name) : entry.name, 0, 0, 0x000000FF));

			if (mCursor == i && mHasBonusSelectedColor)
				entry.data.textCache->setColors(color, mBonusSelectedColor);
			else if (mHasBonusColor)
				entry.data.textCache->setColors(color, mBonusColor);
			else
				entry.data.textCache->setColor(color);

			Vector3f offset(0, y, 0);

			if (mLineCount > 0) // Vertical center
				offset[1] += (int)((entrySize - entry.data.textCache->metrics.size.y()) / 2);

			switch (mAlignment)
			{
			case ALIGN_LEFT:
				offset[0] = mHorizontalMargin;
				break;
			case ALIGN_CENTER:
				offset[0] = (int)((mSize.x() - entry.data.textCache->metrics.size.x()) / 2);
				if (offset[0] < mHorizontalMargin)
					offset[0] = mHorizontalMargin;
				break;
			case ALIGN_RIGHT:
				offset[0] = (mSize.x() - entry.data.textCache->metrics.size.x());
				offset[0] -= mHorizontalMargin;
				if (offset[0] < mHorizontalMargin)
					offset[0] = mHorizontalMargin;
				break;
			}

			// render text
			Transform4x4f drawTrans = trans;

			// currently selected item text might be scrolling
			if ((mCursor == i) && (mMarqueeOffset > 0))
				drawTrans.translate(offset - Vector3f((float)mMarqueeOffset, 0, 0));
			else
				drawTrans.translate(offset);

			if (Settings::DebugText())
			{
				Renderer::setMatrix(drawTrans);
				auto sz = mFont->sizeText(mUppercase ? Utils::String::toUpper(entry.name) : entry.name);
				Renderer::drawRect(0.0f, 0.0f, sz.x(), sz.y(), 0xFF000033, 0xFF000033);
			}

			if (mCursor == i)
			{
				if (mSelectorImage.hasImage())
				{
					//mSelectorImage.setPosition(0.f, y, 0.f);
					mSelectorImage.setPosition(0.f, y + mSelectorOffsetY, 0.f);
					mSelectorImage.render(trans);
				}
				else
				{
					Renderer::setMatrix(trans);
					Renderer::drawRect(0.0f, y + mSelectorOffsetY, mSize.x(), mSelectorHeight,
						mSelectorColor & 0xFFFFFF00 | (unsigned char)((mSelectorColor & 0xFF) * opacity),
						mSelectorColorEnd & 0xFFFFFF00 | (unsigned char)((mSelectorColorEnd & 0xFF) * opacity),
						mSelectorColorGradientHorizontal);
				}
			}
			else if (i == mHotRow)
			{
				Renderer::setMatrix(trans);

				float hotOpacity = 0.1f;
				Renderer::drawRect(0.0f, y + mSelectorOffsetY, mSize.x(), entrySize,
					mSelectorColor & 0xFFFFFF00 | (unsigned char)((mSelectorColor & 0xFF) * opacity * hotOpacity),
					mSelectorColorEnd & 0xFFFFFF00 | (unsigned char)((mSelectorColorEnd & 0xFF) * opacity * hotOpacity),
					mSelectorColorGradientHorizontal);
			}

			font->renderTextCacheEx(entry.data.textCache.get(), drawTrans, mGlowSize, mGlowColor, mGlowOffset, getOpacity());

			// render currently selected item text again if
			// marquee is scrolled far enough for it to repeat
			if (mCursor == i && mMarqueeOffset2 < 0)
			{
				drawTrans = trans;
				drawTrans.translate(offset - Vector3f((float)mMarqueeOffset2, 0, 0));

				font->renderTextCacheEx(entry.data.textCache.get(), drawTrans, mGlowSize, mGlowColor, mGlowOffset, getOpacity());
			}
		}

		if (mItemTemplate.type.empty() && y + entrySize > mSize.y())
			break;
	}

	Renderer::popClipRect();

	listRenderTitleOverlay(trans);

	GuiComponent::renderChildren(trans);

	if (mScrollbar.isEnabled())
	{
		mScrollbar.setContainerBounds(GuiComponent::getPosition(), GuiComponent::getSize());
		mScrollbar.setRange(0, getTotalRowHeight(), mSize.y());
		mScrollbar.setScrollPosition(hasGroups() ? mCameraOffset : startEntry * entrySize);
		mScrollbar.render(parentTrans);
	}
}

template <typename T>
bool TextListComponent<T>::input(InputConfig* config, Input input)
{
	if (size() > 0)
	{
		if (input.value != 0)
		{
			mGliding = false;

			if (config->isMappedLike("down", input))
			{
				listInput(1);
				return true;
			}

			if (config->isMappedLike("up", input))
			{
				listInput(-1);
				return true;
			}
			if (config->isMappedTo("pagedown", input))
			{
				listInput(10);
				return true;
			}

			if (config->isMappedTo("pageup", input))
			{
				listInput(-10);
				return true;
			}
		}
		else {
			if (config->isMappedLike("down", input) || config->isMappedLike("up", input) ||
				config->isMappedLike("pagedown", input) || config->isMappedLike("pageup", input))
			{
				stopScrolling();
			}
		}
	}

	return GuiComponent::input(config, input);
}

template <typename T>
void TextListComponent<T>::update(int deltaTime)
{
	if (mTimeHoldingButton >= 0)
	{
		mTimeHoldingButton += deltaTime;

		if (mTimeHoldingButton >= HOLD_TIME)
		{
			mTimeHoldingButton = -1;
			mHotRow = -1;
			mPressedPoint = Vector2i(-1, -1);

			longMouseClick.invoke([&](ILongMouseClickEvent* c) { c->onLongMouseClick(this); });
		}
	}

	mScrollbar.update(deltaTime);

	ensureLayout();
	updateGlide(deltaTime);

	for (auto& group : mGroups)
		if (group.component != nullptr)
			group.component->update(deltaTime);

	if (!mItemTemplate.type.empty() && !mEntries.empty())
	{
		int first, end;
		getRowRange(getRowHeight(), first, end);
		for (int i = first; i < end; i++)
		{
			auto& entry = mEntries.at(i);
			if (entry.data.itemTemplate && entry.data.itemTemplate->isShowing())
				entry.data.itemTemplate->update(deltaTime);
		}
	}

	listUpdate(deltaTime);

	if (!isScrolling() && size() > 0)
	{
		// always reset the marquee offsets
		mMarqueeOffset = 0;
		mMarqueeOffset2 = 0;

		std::string name = mEntries.at((unsigned int)mCursor).name;
		if (mUppercase)
			name = Utils::String::toUpper(name);

		// if we're not scrolling and this object's text goes outside our size, marquee it!
		const float textLength = mFont->sizeText(name).x();
		const float limit = mSize.x() - mHorizontalMargin * 2;

		if (textLength > limit)
		{
			// loop
			// pixels per second ( based on nes-mini font at 1920x1080 to produce a speed of 200 )
			const float speed = mFont->sizeText("ABCDEFGHIJKLMNOPQRSTUVWXYZ").x() * 0.247f;
			const float delay = 3000;
			const float scrollLength = textLength;
			const float returnLength = speed * 1.5f;
			const float scrollTime = (scrollLength * 1000) / speed;
			const float returnTime = (returnLength * 1000) / speed;
			const int   maxTime = (int)(delay + scrollTime + returnTime);

			mMarqueeTime += deltaTime;
			while (mMarqueeTime > maxTime)
				mMarqueeTime -= maxTime;

			mMarqueeOffset = (int)(Math::Scroll::loop(delay, scrollTime + returnTime, (float)mMarqueeTime, scrollLength + returnLength));

			if (mMarqueeOffset > (scrollLength - (limit - returnLength)))
				mMarqueeOffset2 = (int)(mMarqueeOffset - (scrollLength + returnLength));
		}
	}

	GuiComponent::update(deltaTime);
}

//list management stuff
template <typename T>
void TextListComponent<T>::add(const std::string& name, const T& obj, unsigned int color)
{
	assert(color < COLOR_ID_COUNT);

	typename IList<TextListData, T>::Entry entry;
	entry.name = name;
	entry.object = obj;
	entry.data.colorId = color;
	entry.data.sourceIndex = mNextSourceIndex++;
	static_cast<IList< TextListData, T >*>(this)->add(entry);
	mLayoutDirty = true;
}

template <typename T>
void TextListComponent<T>::onSizeChanged()
{
	IList<TextListData, T>::onSizeChanged();
	updateCameraOffset();
}

template <typename T>
void TextListComponent<T>::updateCameraOffset()
{
	auto rowHeight = getRowHeight();
	auto totalHeight = getTotalRowHeight();

	// move the camera to scroll
	if (totalHeight > mSize.y() && mCursor < mEntries.size())
	{
		mCameraOffset = getRowTop(mCursor) + ((rowHeight - mSize.y()) / 2.0f);

		if (mCameraOffset < 0)
			mCameraOffset = 0;
		else if (mCameraOffset + mSize.y() > totalHeight)
			mCameraOffset = totalHeight - mSize.y();
	}
	else
		mCameraOffset = 0;
}

template <typename T>
void TextListComponent<T>::getRowRange(float rowHeight, int& first, int& end) const
{
	first = end = 0;
	if (rowHeight <= 0)
		return;

	// Include the partial row and keep two extra template rows on either side.
	int start = (int)(mCameraOffset / rowHeight);
	if (hasGroups() && !mRowTop.empty()) // last row starting at or above the camera
		start = Math::max(0, (int)(std::upper_bound(mRowTop.cbegin(), mRowTop.cend(), mCameraOffset) - mRowTop.cbegin()) - 1);
	const int rows = mLineCount > 0 ? mLineCount : (int)(mSize.y() / rowHeight);
	const int padding = mItemTemplate.type.empty() ? 0 : 2;
	first = Math::max(0, start - padding);
	end = Math::min((int)mEntries.size(), start + rows + 1 + padding);
}

template <typename T>
float TextListComponent<T>::getRowHeight() const
{
	return mLineCount > 0 ? (mSize.y() / (float) mLineCount) : (Math::max(mFont->getHeight(1.0), (float)mFont->getSize()) * mLineSpacing);
}

template <typename T>
float TextListComponent<T>::getTotalRowHeight() const
{
	return hasGroups() ? mGroupedHeight : getRowHeight() * mEntries.size();
}

template <typename T>
void TextListComponent<T>::onCursorChanged(const CursorState& state)
{
	mMarqueeOffset = 0;
	mMarqueeOffset2 = 0;
	mMarqueeTime = 0;

	mScrollbar.onCursorChanged();

	ensureLayout();
	updateCameraOffset();

	if (mLastCursor != mCursor || mLastCursorState != state)
	{
		if (mCursor >= 0 && mCursor < mEntries.size())
		{
			typename IList<TextListData, T>::Entry& entry = mEntries.at(mCursor);
			if (entry.data.itemTemplate)
			{
				if (entry.data.itemTemplate->selectStoryboard("activate") || entry.data.itemTemplate->selectStoryboard())
				{
					entry.data.itemTemplate->startStoryboard();
					entry.data.itemTemplate->update(0);
				}
			}
		}

		if (mLastCursor >= 0 && mLastCursor != mCursor && mLastCursor < mEntries.size())
		{
			typename IList<TextListData, T>::Entry& entry = mEntries.at(mLastCursor);
			if (entry.data.itemTemplate)
			{
				if (entry.data.itemTemplate->selectStoryboard("deactivate") || entry.data.itemTemplate->selectStoryboard())
				{
					entry.data.itemTemplate->startStoryboard();
					entry.data.itemTemplate->update(0);
				} 
			}
		}

		if (mCursorChangedCallback)
			mCursorChangedCallback(state);

		mLastCursor = mCursor;
		mLastCursorState = state;
	}
}

template <typename T>
void TextListComponent<T>::applyTheme(const std::shared_ptr<ThemeData>& theme, const std::string& view, const std::string& element, unsigned int properties)
{
	GuiComponent::applyTheme(theme, view, element, properties);

	const ThemeData::ThemeElement* elem = theme->getElement(view, element, "textlist");
	if (!elem)
		return;

	mScrollbar.fromTheme(theme, view, element, "textlist");


	if (elem)
	{
		auto itemTemplate = std::find_if(elem->children.cbegin(), elem->children.cend(), [](const std::pair<std::string, ThemeData::ThemeElement> ss) { return ss.first == "itemTemplate"; });
		if (itemTemplate != elem->children.cend())
			mItemTemplate = itemTemplate->second;

		auto groupTemplate = std::find_if(elem->children.cbegin(), elem->children.cend(), [](const std::pair<std::string, ThemeData::ThemeElement>& child) { return child.first == "groupTemplate"; });
		mGroupTemplate = groupTemplate != elem->children.cend() ? groupTemplate->second : ThemeData::ThemeElement();
	}

	mThemeData = theme;
	mViewName = view;

	const float screenHeight = (float)Renderer::getScreenHeight();

	if (elem->has("groupBy"))
		mGroupBy = elem->get<std::string>("groupBy");
	else if (elem->has("groupBy_binding"))
		mGroupBy = "=" + elem->get<std::string>("groupBy_binding");

	if (elem->has("groupHeight"))
	{
		float height = elem->get<float>("groupHeight");
		mGroupHeaderHeight = std::abs(height) < 1 ? height * screenHeight : height;
	}

	if (elem->has("groupSpacing"))
	{
		float spacing = elem->get<float>("groupSpacing");
		mGroupSpacing = std::abs(spacing) < 1 ? spacing * screenHeight : spacing;
	}

	if (elem->has("groupsAtStart"))
		mGroupsAtStart = Utils::String::split(elem->get<std::string>("groupsAtStart"), ';', true);

	if (elem->has("groupsAtEnd"))
		mGroupsAtEnd = Utils::String::split(elem->get<std::string>("groupsAtEnd"), ';', true);

	if (elem->has("sortBy"))
		mSortBy = elem->get<std::string>("sortBy");

	if (elem->has("sortDescending"))
		mSortDescending = elem->get<bool>("sortDescending");

	mLayoutDirty = true;


	using namespace ThemeFlags;
	if (properties & COLOR)
	{
		if (elem->has("selectorColor"))
		{
			setSelectorColor(elem->get<unsigned int>("selectorColor"));
			setSelectorColorEnd(elem->get<unsigned int>("selectorColor"));
		}
		if (elem->has("selectorColorEnd"))
			setSelectorColorEnd(elem->get<unsigned int>("selectorColorEnd"));
		if (elem->has("selectorGradientType"))
			setSelectorColorGradientHorizontal(elem->get<std::string>("selectorGradientType").compare("horizontal"));
		if (elem->has("selectedColor"))
			setSelectedColor(elem->get<unsigned int>("selectedColor"));
		if (elem->has("primaryColor"))
			setColor(0, elem->get<unsigned int>("primaryColor"));
		if (elem->has("secondaryColor"))
			setColor(1, elem->get<unsigned int>("secondaryColor"));
		if (elem->has("extraTextColor"))
			setBonusTextColor(elem->get<unsigned int>("extraTextColor"));
		if (elem->has("extraTextSelectedColor"))
			setBonusSelectedTextColor(elem->get<unsigned int>("extraTextSelectedColor"));

		if (elem->has("glowColor"))
			mGlowColor = elem->get<unsigned int>("glowColor");
		else
			mGlowColor = 0;

		if (elem->has("glowSize"))
			mGlowSize = (int)elem->get<float>("glowSize");

		if (elem->has("glowOffset"))
			mGlowOffset = elem->get<Vector2f>("glowOffset");
	}

	setFont(Font::getFromTheme(elem, properties, mFont));
	const float selectorHeight = Math::max(mFont->getHeight(1.0), (float)mFont->getSize()) * mLineSpacing;
	setSelectorHeight(selectorHeight);

	if (properties & SOUND && elem->has("scrollSound"))
		mScrollSound = elem->get<std::string>("scrollSound");

	if (properties & ALIGNMENT)
	{
		if (elem->has("alignment"))
		{
			const std::string& str = elem->get<std::string>("alignment");
			if (str == "left")
				setAlignment(ALIGN_LEFT);
			else if (str == "center")
				setAlignment(ALIGN_CENTER);
			else if (str == "right")
				setAlignment(ALIGN_RIGHT);
			else
				LOG(LogError) << "Unknown TextListComponent alignment \"" << str << "\"!";
		}

		if (elem->has("horizontalMargin"))
			mHorizontalMargin = elem->get<float>("horizontalMargin") * (this->mParent ? this->mParent->getSize().x() : (float)Renderer::getScreenWidth());
	}

	if (properties & FORCE_UPPERCASE && elem->has("forceUppercase"))
		setUppercase(elem->get<bool>("forceUppercase"));

	if (properties & LINE_SPACING)
	{
		if (elem->has("lines"))
		{
			mLineCount = (int)elem->get<float>("lines");
			if (mLineCount > 0)
				setSelectorHeight(mSize.y() / mLineCount);
		}
		else
			mLineCount = -1;

		if (elem->has("lineSpacing"))
			setLineSpacing(elem->get<float>("lineSpacing"));

		if (elem->has("selectorHeight"))
			setSelectorHeight(elem->get<float>("selectorHeight") * Renderer::getScreenHeight());

		if (elem->has("selectorOffsetY"))
		{
			float scale = this->mParent ? this->mParent->getSize().y() : (float)Renderer::getScreenHeight();
			setSelectorOffsetY(elem->get<float>("selectorOffsetY") * scale);
		}
		else
			setSelectorOffsetY(0.0);
	}

	if (elem->has("selectorImagePath"))
	{
		std::string path = elem->get<std::string>("selectorImagePath");
		bool tile = elem->has("selectorImageTile") && elem->get<bool>("selectorImageTile");
		mSelectorImage.setImage(path, tile);
		mSelectorImage.setSize(mSize.x(), mSelectorHeight);
		mSelectorImage.setColorShift(mSelectorColor);
		mSelectorImage.setColorShiftEnd(mSelectorColorEnd);
	}
	else {
		mSelectorImage.setImage("");
	}
}

template <typename T>
bool TextListComponent<T>::hitTest(int x, int y, Transform4x4f& parentTransform, std::vector<GuiComponent*>* pResult)
{
	Transform4x4f trans = parentTransform * getTransform();

	bool ret = false;

	ensureLayout();

	mHotRow = -1;

	auto rect = Renderer::getScreenRect(trans, getSize(), true);
	if (x != -1 && y != -1 && rect.contains(x, y))
	{
		ret = true;

		float rowHeight = getRowHeight();
		Vector2f itemSize(getSize().x(), rowHeight);

		for (int i = 0; i < (int)mEntries.size(); i++)
		{
			const float ry = getRowTop(i) - mCameraOffset;
			if (ry > mSize.y())
				break;

			if (ry + rowHeight < 0)
				continue;

			Transform4x4f ti = trans;
			ti.translate(0, ry);

			if (Renderer::getScreenRect(ti, itemSize, true).contains(x, y))
			{
				mHotRow = i;
				break;
			}
		}

		if (pResult != nullptr)
			pResult->push_back(this);

		trans.translate(0, -mCameraOffset);

		for (int i = 0; i < getChildCount(); i++)
			ret |= getChild(i)->hitTest(x, y, trans, pResult);
	}

	return ret;
}

template <typename T>
bool TextListComponent<T>::onMouseClick(int button, bool pressed, int x, int y)
{
	if (button == 1)
	{
		mTimeHoldingButton = -1;

		if (pressed)
		{
			// Touching a gliding list only stops it : no selection, no click
			const bool wasGliding = mGliding;
			mGliding = false;
			mPressedTicks = SDL_GetTicks();
			mDragSamples.clear();
			mDragDistance = 0;

			if (!wasGliding && mHotRow == mCursor)
				mPressedRow = mHotRow;
			else
				mPressedRow = -1;

			if (!wasGliding && mHotRow >= 0)
			{
				float camOffset = mCameraOffset;
				mCursor = mHotRow;
				onCursorChanged(CURSOR_STOPPED);
				mCameraOffset = camOffset;			

				mTimeHoldingButton = 0;
			}

			mPressedPoint = Vector2i(x, y);
			mWindow->setMouseCapture(this);
		}
		else if (mWindow->hasMouseCapture(this))
		{
			mWindow->releaseMouseCapture();

			auto row = mPressedRow;
			mPressedRow = -1;
			mPressedPoint = Vector2i(-1, -1);
			mTimeHoldingButton = -1;

			const bool dragged = mDragDistance > TEXTLIST_DRAG_THRESHOLD;
			if (dragged)
				startGlide(getReleaseVelocity());

			if (!dragged && row >= 0 && row == mHotRow && mCursor == row)
				InputManager::getInstance()->sendMouseClick(mWindow, 1);
		}

		return true;
	}

	return false;
}

template <typename T>
void TextListComponent<T>::onMouseMove(int x, int y)
{
	if (mPressedPoint.x() != -1 && mPressedPoint.y() != -1 && mWindow->hasMouseCapture(this))
	{
		mTimeHoldingButton = -1;
		mHotRow = -1;

		float yOffset = getTotalRowHeight();
		yOffset -= getSize().y();
		if (yOffset <= 0)
			return;

		const float delta = mPressedPoint.y() - y;
		mDragDistance += std::fabs(delta);
		mDragSamples.push_back(std::make_pair((unsigned int)SDL_GetTicks(), delta));

		mCameraOffset += delta;

		if (mCameraOffset < 0)
			mCameraOffset = 0;

		if (mCameraOffset > yOffset)
			mCameraOffset = yOffset;

		mPressedPoint = Vector2i(x, y);
	}
}

// Speed of the finger when it was lifted, in pixels per millisecond
template <typename T>
float TextListComponent<T>::getReleaseVelocity()
{
	const unsigned int now = SDL_GetTicks();

	float distance = 0;
	for (const auto& sample : mDragSamples)
		if (now - sample.first <= TEXTLIST_VELOCITY_WINDOW)
			distance += sample.second;

	mDragSamples.clear();

	const int duration = Math::max(16, Math::min(TEXTLIST_VELOCITY_WINDOW, (int)(now - mPressedTicks)));
	return distance / duration;
}

template <typename T>
void TextListComponent<T>::startGlide(float velocity)
{
	const float maxCamera = getTotalRowHeight() - mSize.y();
	if (maxCamera <= 0 || std::fabs(velocity) < TEXTLIST_INERTIA_MIN_VELOCITY)
		return;

	const float maxTravel = TEXTLIST_INERTIA_MAX_PAGES * mSize.y();
	const float travel = Math::max(-maxTravel, Math::min(maxTravel, velocity * TEXTLIST_INERTIA_TIME_CONSTANT));
	const float target = Math::max(0.0f, Math::min(mCameraOffset + travel, maxCamera));

	mGlideStart = mGlideCamera = mCameraOffset;
	mGlideDistance = target - mCameraOffset;
	if (mGlideDistance == 0)
		return;

	// With a cubic ease out, duration = 3 * distance / speed keeps the speed of the finger
	const int duration = (int)(3.0f * std::fabs(mGlideDistance) / std::fabs(velocity));
	mGlideDuration = Math::max(TEXTLIST_INERTIA_MIN_DURATION, Math::min(TEXTLIST_INERTIA_MAX_DURATION, duration));
	mGlideElapsed = 0;
	mGliding = true;
}

template <typename T>
void TextListComponent<T>::updateGlide(int deltaTime)
{
	if (!mGliding)
		return;

	// The camera has been moved from outside (cursor, size, layout) : let that change win
	if (mCameraOffset != mGlideCamera)
	{
		mGliding = false;
		return;
	}

	mGlideElapsed += deltaTime;
	if (mGlideElapsed >= mGlideDuration)
		mGliding = false;

	// Cubic ease out : the speed reaches zero exactly on the target
	const float remaining = mGliding ? 1.0f - (float)mGlideElapsed / mGlideDuration : 0.0f;
	mCameraOffset = mGlideStart + mGlideDistance * (1.0f - remaining * remaining * remaining);
	mGlideCamera = mCameraOffset;
}

template <typename T>
bool TextListComponent<T>::onMouseWheel(int delta)
{
	mGliding = false;
	listInput(-delta);
	mScrollVelocity = 0;
	mTimeHoldingButton = -1;
	mHotRow = -1;
	return true;
}

template<typename T>
void TextListComponent<T>::setOpacity(unsigned char opacity)
{
	IList<TextListData, T>::setOpacity(opacity);

	for (auto& group : mGroups)
		if (group.component != nullptr)
			group.component->setOpacity(opacity);

	if (!mItemTemplate.type.empty())
	{
		for (unsigned int i = 0; i < mEntries.size(); i++)
		{
			auto& entry = mEntries.at(i);
			if (entry.data.itemTemplate != nullptr)
				entry.data.itemTemplate->setOpacity(opacity);
		}
	}
}

template<typename T>
void TextListComponent<T>::onShow()
{
	IList<TextListData, T>::onShow();	

	for (auto& group : mGroups)
		if (group.component != nullptr)
			group.component->onShow();

	if (!mItemTemplate.type.empty())
	{
		for (unsigned int i = 0; i < mEntries.size(); i++)
		{
			auto& entry = mEntries.at(i);
			if (entry.data.itemTemplate)
				entry.data.itemTemplate->onShow();
		}
	}

	mMarqueeOffset = 0;
	mMarqueeOffset2 = 0;
	mMarqueeTime = 0;

	mScrollbar.onCursorChanged();
}

template<typename T>
void TextListComponent<T>::onHide()
{
	IList<TextListData, T>::onHide();
	mGliding = false;

	for (auto& group : mGroups)
		if (group.component != nullptr)
			group.component->onHide();

	if (!mItemTemplate.type.empty())
	{
		for (unsigned int i = 0; i < mEntries.size(); i++)
		{
			auto& entry = mEntries.at(i);
			if (entry.data.itemTemplate)
				entry.data.itemTemplate->onHide();
		}
	}
}

template <typename T>
float TextListComponent<T>::getRowTop(int index) const
{
	if (hasGroups() && index >= 0 && index < (int)mRowTop.size())
		return mRowTop[index];

	return index * getRowHeight();
}

template <typename T>
void TextListComponent<T>::invalidateLayout()
{
	mLayoutDirty = true;
	ensureLayout();
	updateCameraOffset();
}

// Reorders the entries and computes row positions. Called lazily, after entries or settings changed.
template <typename T>
void TextListComponent<T>::ensureLayout()
{
	const float rowHeight = getRowHeight();
	if (!mLayoutDirty && mLayoutCount == (int)mEntries.size() && mLayoutRowHeight == rowHeight)
		return;

	mLayoutDirty = false;
	mLayoutCount = (int)mEntries.size();
	mLayoutRowHeight = rowHeight;

	mGroups.clear();
	mRowTop.clear();
	mGroupedHeight = 0;

	std::vector<std::string> keys;
	if (hasGroups())
	{
		keys.reserve(mEntries.size());
		for (const auto& entry : mEntries)
		{
			IBindable* bindable = getBindable(entry);
			if (bindable == nullptr)
				keys.push_back("");
			else if (mGroupBy.size() > 1 && mGroupBy[0] == '=')
				keys.push_back(BindingManager::evaluateBindableExpression(mGroupBy.substr(1), bindable));
			else
				keys.push_back(bindable->getProperty(mGroupBy).toString());
		}
	}

	const bool reordered = arrangeEntries(keys);

	if (hasGroups())
	{
		const float headerHeight = mGroupHeaderHeight > 0 ? mGroupHeaderHeight : rowHeight;
		float y = 0;

		mRowTop.reserve(mEntries.size());

		for (int i = 0; i < (int)mEntries.size(); i++)
		{
			const std::string& key = keys[i];
			if (mGroups.empty() || mGroups.back().label != key)
			{
				if (!mGroups.empty())
					y += mGroupSpacing;

				TextListGroup group;
				group.label = key;
				group.y = y;
				mGroups.push_back(group);

				y += headerHeight;
			}

			mGroups.back().count++;
			mRowTop.push_back(y);
			y += rowHeight;
		}

		mGroupedHeight = y;

		if (mGroups.size() <= 1)
		{
			mGroups.clear();
			mRowTop.clear();
			mGroupedHeight = 0;
		}
	}

	if (reordered)
		mLastCursor = -1;

	updateCameraOffset();
}

// groupKeys is permuted along with the entries. Returns true if the order changed.
template <typename T>
bool TextListComponent<T>::arrangeEntries(std::vector<std::string>& groupKeys)
{
	if (groupKeys.empty() && mSortBy.empty() && !mEntriesReordered)
		return false;

	const int count = (int)mEntries.size();

	std::vector<int> sourceIndex(count);
	std::vector<std::string> sortValues;

	for (int i = 0; i < count; i++)
	{
		sourceIndex[i] = mEntries[i].data.sourceIndex;

		if (!mSortBy.empty())
		{
			IBindable* bindable = getBindable(mEntries[i]);
			sortValues.push_back(bindable ? bindable->getProperty(mSortBy).toString() : std::string());
		}
	}

	const std::vector<int> order = computeListOrder(groupKeys, sortValues, sourceIndex,
		mGroupSortByLabel, mSortDescending, mGroupsAtStart, mGroupsAtEnd);

	mEntriesReordered = !groupKeys.empty() || !mSortBy.empty();

	if (std::is_sorted(order.cbegin(), order.cend()))
		return false;

	std::vector<typename IList<TextListData, T>::Entry> sorted;
	sorted.reserve(count);

	std::vector<std::string> sortedKeys;
	int cursor = mCursor;

	for (int k = 0; k < count; k++)
	{
		if (order[k] == mCursor)
			cursor = k;

		sorted.push_back(std::move(mEntries[order[k]]));

		if (!groupKeys.empty())
			sortedKeys.push_back(groupKeys[order[k]]);
	}

	mEntries = std::move(sorted);
	mCursor = cursor;
	mHotRow = -1;
	mPressedRow = -1;

	groupKeys = std::move(sortedKeys);
	return true;
}

template <typename T>
void TextListComponent<T>::ensureGroupComponent(TextListGroup& group)
{
	if (group.component != nullptr)
		return;

	const Vector2f size(mSize.x(), mGroupHeaderHeight > 0 ? mGroupHeaderHeight : getRowHeight());

	if (!mGroupTemplate.type.empty())
	{
		group.component = std::make_shared<GuiComponent>(mWindow);
		group.component->setSize(size.x(), size.y());
		group.component->applyStoryboard(&mGroupTemplate);
		group.component->loadThemedChildren(&mGroupTemplate);

		GroupBinding binding(group.label, group.count);
		group.component->updateBindings(&binding);
	}
	else
	{
		auto text = std::make_shared<TextComponent>(mWindow);
		text->setFont(mFont);
		text->setColor(mColors[1]);
		text->setVerticalAlignment(::ALIGN_CENTER);

		auto theme = ThemeData::getMenuTheme();
		if (theme && theme->Group.visible)
		{
			if (theme->Group.font != nullptr)
				text->setFont(theme->Group.font);

			if (theme->Group.color != 0)
				text->setColor(theme->Group.color);
		}

		if (mThemeData)
			text->applyTheme(mThemeData, mViewName, "listgroup", ThemeFlags::ALL & ~(ThemeFlags::POSITION | ThemeFlags::SIZE));

		text->setSize(size.x(), size.y());
		text->setText(group.label);
		group.component = text;
	}

	group.component->setOpacity(getOpacity());

	if (isShowing())
		group.component->onShow();
}

// Physical index -> rank in insertion order
template <typename T>
int TextListComponent<T>::toSourceIndex(int index) const
{
	if (!mEntriesReordered || index < 0 || index >= (int)mEntries.size())
		return index;

	const int source = mEntries[index].data.sourceIndex;
	int rank = 0;
	for (const auto& entry : mEntries)
		if (entry.data.sourceIndex < source)
			rank++;

	return rank;
}

template <typename T>
void TextListComponent<T>::setCursorIndex(int index, bool force)
{
	ensureLayout();

	if (mEntriesReordered && index >= 0 && index < (int)mEntries.size())
	{
		std::vector<std::pair<int, int>> positions; // sourceIndex, physical index
		positions.reserve(mEntries.size());
		for (int i = 0; i < (int)mEntries.size(); i++)
			positions.emplace_back(mEntries[i].data.sourceIndex, i);

		std::nth_element(positions.begin(), positions.begin() + index, positions.end());
		index = positions[index].second;
	}

	IList<TextListData, T>::setCursorIndex(index, force);
}

template <typename T>
std::vector<T> TextListComponent<T>::getObjects()
{
	ensureLayout();

	if (!mEntriesReordered)
		return IList<TextListData, T>::getObjects();

	std::vector<std::pair<int, int>> positions;
	positions.reserve(mEntries.size());
	for (int i = 0; i < (int)mEntries.size(); i++)
		positions.emplace_back(mEntries[i].data.sourceIndex, i);

	std::sort(positions.begin(), positions.end());

	std::vector<T> objects;
	objects.reserve(positions.size());
	for (const auto& position : positions)
		objects.push_back(mEntries[position.second].object);

	return objects;
}

template <typename T>
void TextListComponent<T>::clear()
{
	mNextSourceIndex = 0;
	mEntriesReordered = false;
	mLayoutDirty = true;
	mGroups.clear();
	mRowTop.clear();
	mGroupedHeight = 0;
	mGliding = false;
	IList<TextListData, T>::clear();
}

template <typename T>
bool TextListComponent<T>::remove(const T& obj)
{
	mLayoutDirty = true;
	const bool ret = IList<TextListData, T>::remove(obj);
	ensureLayout();
	updateCameraOffset();
	return ret;
}

#endif // ES_APP_COMPONENTS_TEXT_LIST_COMPONENT_H
