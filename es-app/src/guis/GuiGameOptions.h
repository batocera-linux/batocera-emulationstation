#pragma once
#ifndef ES_APP_GUIS_GUI_GAME_OPTIONS_H
#define ES_APP_GUIS_GUI_GAME_OPTIONS_H

#include "components/MenuComponent.h"
#include "components/OptionListComponent.h"
#include "FileData.h"
#include "GuiComponent.h"

class IGameListView;
class SystemData;

class GuiGameOptions : public GuiComponent
{
public:
	bool closeForScreenSaver() override { close(); return true; }
	GuiGameOptions(Window* window, FileData* game);
	virtual ~GuiGameOptions();

	virtual bool input(InputConfig* config, Input input) override;
	virtual std::vector<HelpPrompt> getHelpPrompts() override;
	virtual HelpStyle getHelpStyle() override;

	static std::vector<std::string> gridSizes;
	static void deleteGame(FileData* file);
	static void confirmDeleteGame(Window* window, FileData* file, const std::function<void()>& onConfirm = nullptr);
	static void holdToDeleteGame(Window* window, FileData* file, InputConfig* config = nullptr);
	static bool isDeleteGameShortcut(InputConfig* config, Input input);

	void close();

	virtual bool hitTest(int x, int y, Transform4x4f& parentTransform, std::vector<GuiComponent*>* pResult = nullptr) override;
	virtual bool onMouseClick(int button, bool pressed, int x, int y);

private:
	inline void addSaveFunc(const std::function<void()>& func) { mSaveFuncs.push_back(func); };		
	void openMetaDataEd();

	std::string getCustomCollectionName();
	void deleteCollection();

	MenuComponent mMenu;

	FileData* mGame;
	SystemData* mSystem;
	IGameListView* getGamelist();

	bool mHasAdvancedGameOptions;


	std::vector<std::function<void()>> mSaveFuncs;
	bool mReloadAll;	
};

#endif // ES_APP_GUIS_GUI_GAME_OPTIONS_H
