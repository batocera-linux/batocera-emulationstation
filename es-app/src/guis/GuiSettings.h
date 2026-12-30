#pragma once
#ifndef ES_APP_GUIS_GUI_SETTINGS_H
#define ES_APP_GUIS_GUI_SETTINGS_H

#include "components/MenuComponent.h"
#include "guis/GuiFileBrowser.h"

class SwitchComponent;

// This is just a really simple template for a GUI that calls some save functions when closed.
class GuiSettings : public GuiComponent
{
public:

	GuiSettings(Window* window, 
		const std::string& title,
		const std::string& customButton = "",
		const std::function<void(GuiSettings*)>& func = nullptr,
		bool animate = false,
		bool tabbedUI = false);

	GuiSettings(Window* window, const std::string& title, bool tabbedUI);

	static std::shared_ptr<OptionListComponent<std::string>> createVideoResolutionModeOptionList(Window* window, std::string configname, std::string configoptname = "videomode", const std::string output = "");
	static std::shared_ptr<OptionListComponent<std::string>> createRatioOptionList(Window* window, std::string configname);

	virtual ~GuiSettings(); // just calls save();

	void save();
	void close();

	bool closeForScreenSaver() override
	{
		// Closing this menu can reload games or change system settings.
		if (mOnFinalizeFunc)
			return false;

		close();
		return true;
	}

	inline void setUpdateType(ComponentListFlags::UpdateType updateType) 
	{ 		
		mMenu.setUpdateType(updateType); 
	}

	inline void clear()
	{
		mMenu.clear();
	}

	inline void addRow(const ComponentListRow& row) 
	{ 
		mMenu.addRow(row); 
	}

        inline void addWithLabel(const std::string& label, const std::shared_ptr<GuiComponent>& comp, bool setCursorHere = false, const std::function<void()>& func = nullptr)
	{ 
		mMenu.addWithLabel(label, comp, func, "", setCursorHere);
	}

	inline void addWithDescription(const std::string& label, const std::string& description, const std::shared_ptr<GuiComponent>& comp, bool setCursorHere = false) 
	{ 
		mMenu.addWithDescription(label, description, comp, nullptr, "", setCursorHere, true); 
	}

	inline void addWithDescription(const std::string& label, const std::string& description, const std::shared_ptr<GuiComponent>& comp, const std::function<void()>& func, const std::string iconName = "", bool setCursorHere = false, /*bool invert_when_selected = true,*/ bool multiLine = false) 
	{ 
		mMenu.addWithDescription(label, description, comp, func, iconName, setCursorHere, multiLine); 
	}

	inline void addSaveFunc(const std::function<void()>& func) 
	{ 
		mSaveFuncs.push_back(func); 
	}

	inline void addEntry(const std::string name, bool add_arrow = false, const std::function<void()>& func = nullptr, const std::string iconName = "", bool onButtonRelease = false, bool setCursorHere = false) 
	{ 
		mMenu.addEntry(name, add_arrow, func, iconName, setCursorHere, onButtonRelease); 
	}

	inline void addGroup(const std::string& label) 
	{ 
		mMenu.addGroup(label); 
	}

	inline void removeLastRowIfGroup() 
	{ 
		mMenu.removeLastRowIfGroup(); 
	}

	inline void updateSize()
	{
		mMenu.updateSize();
	}
	
	void addInputTextConfigRow(const std::string& title, const std::string& settingsID, bool password, bool storeInSettings = false, const std::function<void(Window*, std::string/*title*/, std::string /*value*/, const std::function<void(std::string)>& onsave)>& customEditor = nullptr);
  	void addInputTextRow(const std::string& title, const std::string& value, bool password, const std::function<void(Window*, std::string/*title*/, std::string /*value*/, const std::function<void(std::string)>& onsave)>& customEditor = nullptr, const std::function<void(std::string)>& onsave = nullptr);
	void addFileBrowser(const std::string& title, const std::string& settingsID, GuiFileBrowser::FileTypes type, bool storeInSettings = false);
	
	std::shared_ptr<SwitchComponent> addSwitch(const std::string& title, const std::string& settingsID, bool storeInSettings, const std::function<void()>& onChanged = nullptr, bool setCursorHere = false) { return addSwitch(title, "", settingsID, storeInSettings, onChanged, setCursorHere); }
	std::shared_ptr<SwitchComponent> addSwitch(const std::string& title, const std::string& description, const std::string& settingsID, bool storeInSettings, const std::function<void()>& onChanged, bool setCursorHere = false);

	std::shared_ptr<OptionListComponent<std::string>> addOptionList(const std::string& title, const std::vector<std::pair<std::string, std::string>>& values, const std::string& settingsID, bool storeInSettings, const std::function<void()>& onChanged = nullptr) { return addOptionList(title, "", values, settingsID, storeInSettings, onChanged); }
	std::shared_ptr<OptionListComponent<std::string>> addOptionList(const std::string& title, const std::string& description, const std::vector<std::pair<std::string, std::string>>& values, const std::string& settingsID, bool storeInSettings, const std::function<void()>& onChanged);

	void addSubMenu(const std::string& label, const std::function<void()>& func);

    inline void setSave(bool sav) { mDoSave = sav; };

	bool input(InputConfig* config, Input input) override;
	std::vector<HelpPrompt> getHelpPrompts() override;
	HelpStyle getHelpStyle() override;

	MenuComponent& getMenu() { return mMenu; }

	inline void onFinalize(const std::function<void()>& func) { mOnFinalizeFunc = func; };

	bool getVariable(const std::string name) 
	{
		if (mVariableMap.find(name) == mVariableMap.cend())
			return false;

		return mVariableMap[name];
	}

	void setCloseButton(const std::string name) { mCloseButton = name; }
	void setVariable(const std::string name, bool value) { mVariableMap[name] = value; }

	void setTitle(const std::string title) { mMenu.setTitle(title); }
	void setSubTitle(const std::string text) { mMenu.setSubTitle(text); }
	void setTitleImage(std::shared_ptr<ImageComponent> titleImage, bool replaceTitle = false) { mMenu.setTitleImage(titleImage, replaceTitle); }

	bool checkNetwork();

	virtual bool onMouseClick(int button, bool pressed, int x, int y);
	
	// Tabs
	void addTab(const std::string label, const std::string value = "", bool setCursorHere = false) { mMenu.addTab(label, value, setCursorHere); }
	void setOnTabIndexChanged(const std::function<void()>& callback);
	int getTabIndex();
	std::string getSelectedTab() { return mMenu.getSelectedTab(); }

	void clearSaveFuncs() { mSaveFuncs.clear(); }

protected:		
	virtual void OnTabChanged(int newIndex) { };

	MenuComponent mMenu;

private:
	bool mDoSave = true;

	std::vector< std::function<void()> > mSaveFuncs;
	std::function<void()> mOnFinalizeFunc;

	std::map<std::string, bool> mVariableMap;

	std::string		mCloseButton;
};

#endif // ES_APP_GUIS_GUI_SETTINGS_H
