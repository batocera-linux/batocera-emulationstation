#include "GuiNetworkSettings.h"
#include "SystemConf.h"
#include "components/SwitchComponent.h"
#include "ThemeData.h"
#include "ApiSystem.h"
#include "views/UIModeController.h"
#include "components/OptionListComponent.h"
#include "guis/GuiMsgBox.h"
#include "views/ViewController.h"
#include "Scripting.h"
#include "ThreadedHasher.h"
#include "scrapers/ThreadedScraper.h"
#include "utils/Platform.h"
#include "GuiMenu.h"
#include "guis/GuiWifi.h"
#include "guis/GuiLoading.h"

GuiNetworkSettings::GuiNetworkSettings(Window* window, bool selectWifiEnable) : GuiSettings(window, _("NETWORK SETTINGS").c_str())
{
	bool baseWifiEnabled = SystemConf::getInstance()->getBool("wifi.enabled");

	auto theme = ThemeData::getMenuTheme();
	std::shared_ptr<Font> font = theme->Text.font;
	unsigned int color = theme->Text.color;

	addGroup(_("INFORMATION"));

	auto ip = std::make_shared<TextComponent>(mWindow, ApiSystem::getInstance()->getIpAddress(), font, color);
	addWithLabel(_("IP ADDRESS"), ip);

	auto status = std::make_shared<TextComponent>(mWindow, ApiSystem::getInstance()->ping() ? _("CONNECTED") : _("NOT CONNECTED"), font, color);
	addWithLabel(_("INTERNET STATUS"), status);

	// Network Indicator
	auto networkIndicator = std::make_shared<SwitchComponent>(mWindow);
	networkIndicator->setState(Settings::getInstance()->getBool("ShowNetworkIndicator"));
	addWithLabel(_("SHOW NETWORK INDICATOR"), networkIndicator);
	addSaveFunc([networkIndicator] { Settings::getInstance()->setBool("ShowNetworkIndicator", networkIndicator->getState()); });

	addGroup(_("SETTINGS"));

#if !WIN32
	// Hostname
	addInputTextConfigRow(_("HOSTNAME"), "system.hostname", false);
#endif

	// Wifi enable
	auto enable_wifi = std::make_shared<SwitchComponent>(mWindow);
	enable_wifi->setState(baseWifiEnabled);
	addWithLabel(_("ENABLE WI-FI"), enable_wifi, selectWifiEnable);

	// window, title, settingstring,
	const std::string baseSSID = SystemConf::getInstance()->get("wifi.ssid");
	const std::string baseKEY = SystemConf::getInstance()->get("wifi.key");
#if !WIN32
	const std::string baseOthers = getOtherWifiNetworksState();
	const std::string baseCountry = SystemConf::getInstance()->get("wifi.country");
#endif

	if (baseWifiEnabled)
	{
#if !WIN32
		addSubMenu(_("WI-FI NETWORKS"), [this] { openWifiNetworks(); });

		// Batocera-specific WI-FI COUNTRY option
		auto country_codes = getCountryCodes();
		auto country = std::make_shared<OptionListComponent<std::string>>(mWindow, _("WI-FI COUNTRY"), false);

		country->add(_("N/A"), "", baseCountry.empty());

		for (auto it = country_codes.cbegin(); it != country_codes.cend(); ++it)
			country->add(it->second, it->first, baseCountry == it->first);

		if (country->getSelectedObjects().size() == 0)
			country->selectFirstItem();

		addWithLabel(_("WI-FI COUNTRY"), country);
		addSaveFunc([country] { SystemConf::getInstance()->set("wifi.country", country->getSelected()); });
#else
		addInputTextConfigRow(_("WI-FI SSID"), "wifi.ssid", false, false, &openWifiSettings);
		addInputTextConfigRow(_("WI-FI KEY"), "wifi.key", true);
#endif
	}

	addSaveFunc([baseWifiEnabled, baseSSID, baseKEY,
#if !WIN32
		baseOthers, baseCountry,
#endif
		enable_wifi, window]
		{
			bool wifienabled = enable_wifi->getState();

			SystemConf::getInstance()->setBool("wifi.enabled", wifienabled);

			if (wifienabled)
			{
				std::string newSSID = SystemConf::getInstance()->get("wifi.ssid");
				std::string newKey = SystemConf::getInstance()->get("wifi.key");
#if !WIN32
				std::string newCountry = SystemConf::getInstance()->get("wifi.country");

				const bool primaryChanged = baseSSID != newSSID || baseKEY != newKey;
				const bool countryChanged = baseCountry != newCountry;

				if (!baseWifiEnabled || countryChanged)
				{
					SystemConf::getInstance()->saveSystemConf();

					if (ApiSystem::getInstance()->enableWifi(newSSID, newKey, newCountry))
						window->pushGui(new GuiMsgBox(window, _("WI-FI ENABLED")));
					else
						window->pushGui(new GuiMsgBox(window, _("WI-FI CONFIGURATION ERROR")));
				}
				else if (primaryChanged || baseOthers != getOtherWifiNetworksState())
				{
					SystemConf::getInstance()->saveSystemConf();
					ApiSystem::getInstance()->configureWifi();
				}
#else
				if (baseSSID != newSSID || baseKEY != newKey || !baseWifiEnabled)
				{
					if (ApiSystem::getInstance()->enableWifi(newSSID, newKey))
						window->pushGui(new GuiMsgBox(window, _("WI-FI ENABLED")));
					else
						window->pushGui(new GuiMsgBox(window, _("WI-FI CONFIGURATION ERROR")));
				}
#endif
			}
			else if (baseWifiEnabled)
				ApiSystem::getInstance()->disableWifi();
		});


	enable_wifi->setOnChangedCallback([this, baseWifiEnabled, enable_wifi]()
		{
			bool wifienabled = enable_wifi->getState();
			if (baseWifiEnabled != wifienabled)
			{
				SystemConf::getInstance()->setBool("wifi.enabled", wifienabled);

				if (wifienabled)
				{
#if !WIN32
					std::string country = SystemConf::getInstance()->get("wifi.country");
					ApiSystem::getInstance()->enableWifi(SystemConf::getInstance()->get("wifi.ssid"), SystemConf::getInstance()->get("wifi.key"), country);
#else
					ApiSystem::getInstance()->enableWifi(SystemConf::getInstance()->get("wifi.ssid"), SystemConf::getInstance()->get("wifi.key"));
#endif
				}
				else
					ApiSystem::getInstance()->disableWifi();

				Window* window = mWindow;
				delete this;

				window->pushGui(new GuiNetworkSettings(window, true));
			}
		});
}

void GuiNetworkSettings::openWifiSettings(Window* win, const std::string& title, const std::string& data, const std::function<void(std::string)>& onsave)
{
	win->pushGui(new GuiWifi(win, title, data, onsave));
}

// Provides a complete list of ISO 3166-1 alpha-2 country codes.
std::vector<std::pair<std::string, std::string>> GuiNetworkSettings::getCountryCodes()
{
	return {
		{ "AF", "Afghanistan" }, { "AX", "Åland Islands" }, { "AL", "Albania" }, { "DZ", "Algeria" }, { "AS", "American Samoa" },
		{ "AD", "Andorra" }, { "AO", "Angola" }, { "AI", "Anguilla" }, { "AQ", "Antarctica" }, { "AG", "Antigua and Barbuda" },
		{ "AR", "Argentina" }, { "AM", "Armenia" }, { "AW", "Aruba" }, { "AU", "Australia" }, { "AT", "Austria" },
		{ "AZ", "Azerbaijan" }, { "BS", "Bahamas" }, { "BH", "Bahrain" }, { "BD", "Bangladesh" }, { "BB", "Barbados" },
		{ "BY", "Belarus" }, { "BE", "Belgium" }, { "BZ", "Belize" }, { "BJ", "Benin" }, { "BM", "Bermuda" },
		{ "BT", "Bhutan" }, { "BO", "Bolivia" }, { "BQ", "Bonaire, Sint Eustatius and Saba" }, { "BA", "Bosnia and Herzegovina" }, { "BW", "Botswana" },
		{ "BV", "Bouvet Island" }, { "BR", "Brazil" }, { "IO", "British Indian Ocean Territory" }, { "BN", "Brunei Darussalam" }, { "BG", "Bulgaria" },
		{ "BF", "Burkina Faso" }, { "BI", "Burundi" }, { "CV", "Cabo Verde" }, { "KH", "Cambodia" }, { "CM", "Cameroon" },
		{ "CA", "Canada" }, { "KY", "Cayman Islands" }, { "CF", "Central African Republic" }, { "TD", "Chad" }, { "CL", "Chile" },
		{ "CN", "China" }, { "CX", "Christmas Island" }, { "CC", "Cocos (Keeling) Islands" }, { "CO", "Colombia" }, { "KM", "Comoros" },
		{ "CG", "Congo" }, { "CD", "Congo, Democratic Republic of the" }, { "CK", "Cook Islands" }, { "CR", "Costa Rica" }, { "CI", "Côte d'Ivoire" },
		{ "HR", "Croatia" }, { "CU", "Cuba" }, { "CW", "Curaçao" }, { "CY", "Cyprus" }, { "CZ", "Czechia" },
		{ "DK", "Denmark" }, { "DJ", "Djibouti" }, { "DM", "Dominica" }, { "DO", "Dominican Republic" }, { "EC", "Ecuador" },
		{ "EG", "Egypt" }, { "SV", "El Salvador" }, { "GQ", "Equatorial Guinea" }, { "ER", "Eritrea" }, { "EE", "Estonia" },
		{ "SZ", "Eswatini" }, { "ET", "Ethiopia" }, { "FK", "Falkland Islands (Malvinas)" }, { "FO", "Faroe Islands" }, { "FJ", "Fiji" },
		{ "FI", "Finland" }, { "FR", "France" }, { "GF", "French Guiana" }, { "PF", "French Polynesia" }, { "TF", "French Southern Territories" },
		{ "GA", "Gabon" }, { "GM", "Gambia" }, { "GE", "Georgia" }, { "DE", "Germany" }, { "GH", "Ghana" },
		{ "GI", "Gibraltar" }, { "GR", "Greece" }, { "GL", "Greenland" }, { "GD", "Grenada" }, { "GP", "Guadeloupe" },
		{ "GU", "Guam" }, { "GT", "Guatemala" }, { "GG", "Guernsey" }, { "GN", "Guinea" }, { "GW", "Guinea-Bissau" },
		{ "GY", "Guyana" }, { "HT", "Haiti" }, { "HM", "Heard Island and McDonald Islands" }, { "VA", "Holy See" }, { "HN", "Honduras" },
		{ "HK", "Hong Kong" }, { "HU", "Hungary" }, { "IS", "Iceland" }, { "IN", "India" }, { "ID", "Indonesia" },
		{ "IR", "Iran" }, { "IQ", "Iraq" }, { "IE", "Ireland" }, { "IM", "Isle of Man" }, { "IL", "Israel" },
		{ "IT", "Italy" }, { "JM", "Jamaica" }, { "JP", "Japan" }, { "JE", "Jersey" }, { "JO", "Jordan" },
		{ "KZ", "Kazakhstan" }, { "KE", "Kenya" }, { "KI", "Kiribati" }, { "KP", "Korea, Democratic People's Republic of" }, { "KR", "Korea, Republic of" },
		{ "KW", "Kuwait" }, { "KG", "Kyrgyzstan" }, { "LA", "Lao People's Democratic Republic" }, { "LV", "Latvia" }, { "LB", "Lebanon" },
		{ "LS", "Lesotho" }, { "LR", "Liberia" }, { "LY", "Libya" }, { "LI", "Liechtenstein" }, { "LT", "Lithuania" },
		{ "LU", "Luxembourg" }, { "MO", "Macao" }, { "MG", "Madagascar" }, { "MW", "Malawi" }, { "MY", "Malaysia" },
		{ "MV", "Maldives" }, { "ML", "Mali" }, { "MT", "Malta" }, { "MH", "Marshall Islands" }, { "MQ", "Martinique" },
		{ "MR", "Mauritania" }, { "MU", "Mauritius" }, { "YT", "Mayotte" }, { "MX", "Mexico" }, { "FM", "Micronesia" },
		{ "MD", "Moldova" }, { "MC", "Monaco" }, { "MN", "Mongolia" }, { "ME", "Montenegro" }, { "MS", "Montserrat" },
		{ "MA", "Morocco" }, { "MZ", "Mozambique" }, { "MM", "Myanmar" }, { "NA", "Namibia" }, { "NR", "Nauru" },
		{ "NP", "Nepal" }, { "NL", "Netherlands" }, { "NC", "New Caledonia" }, { "NZ", "New Zealand" }, { "NI", "Nicaragua" },
		{ "NE", "Niger" }, { "NG", "Nigeria" }, { "NU", "Niue" }, { "NF", "Norfolk Island" }, { "MK", "North Macedonia" },
		{ "MP", "Northern Mariana Islands" }, { "NO", "Norway" }, { "OM", "Oman" }, { "PK", "Pakistan" }, { "PW", "Palau" },
		{ "PS", "Palestine, State of" }, { "PA", "Panama" }, { "PG", "Papua New Guinea" }, { "PY", "Paraguay" }, { "PE", "Peru" },
		{ "PH", "Philippines" }, { "PN", "Pitcairn" }, { "PL", "Poland" }, { "PT", "Portugal" }, { "PR", "Puerto Rico" },
		{ "QA", "Qatar" }, { "RE", "Réunion" }, { "RO", "Romania" }, { "RU", "Russian Federation" }, { "RW", "Rwanda" },
		{ "BL", "Saint Barthélemy" }, { "SH", "Saint Helena, Ascension and Tristan da Cunha" }, { "KN", "Saint Kitts and Nevis" }, { "LC", "Saint Lucia" }, { "MF", "Saint Martin (French part)" },
		{ "PM", "Saint Pierre and Miquelon" }, { "VC", "Saint Vincent and the Grenadines" }, { "WS", "Samoa" }, { "SM", "San Marino" }, { "ST", "Sao Tome and Principe" },
		{ "SA", "Saudi Arabia" }, { "SN", "Senegal" }, { "RS", "Serbia" }, { "SC", "Seychelles" }, { "SL", "Sierra Leone" },
		{ "SG", "Singapore" }, { "SX", "Sint Maarten (Dutch part)" }, { "SK", "Slovakia" }, { "SI", "Slovenia" }, { "SB", "Solomon Islands" },
		{ "SO", "Somalia" }, { "ZA", "South Africa" }, { "GS", "South Georgia and the South Sandwich Islands" }, { "SS", "South Sudan" }, { "ES", "Spain" },
		{ "LK", "Sri Lanka" }, { "SD", "Sudan" }, { "SR", "Suriname" }, { "SJ", "Svalbard and Jan Mayen" }, { "SE", "Sweden" },
		{ "CH", "Switzerland" }, { "SY", "Syrian Arab Republic" }, { "TW", "Taiwan" }, { "TJ", "Tajikistan" }, { "TZ", "Tanzania" },
		{ "TH", "Thailand" }, { "TL", "Timor-Leste" }, { "TG", "Togo" }, { "TK", "Tokelau" }, { "TO", "Tonga" },
		{ "TT", "Trinidad and Tobago" }, { "TN", "Tunisia" }, { "TR", "Turkey" }, { "TM", "Turkmenistan" }, { "TC", "Turks and Caicos Islands" },
		{ "TV", "Tuvalu" }, { "UG", "Uganda" }, { "UA", "Ukraine" }, { "AE", "United Arab Emirates" }, { "GB", "United Kingdom" },
		{ "US", "United States of America" }, { "UM", "United States Minor Outlying Islands" }, { "UY", "Uruguay" }, { "UZ", "Uzbekistan" }, { "VU", "Vanuatu" },
		{ "VE", "Venezuela" }, { "VN", "Viet Nam" }, { "VG", "Virgin Islands (British)" }, { "VI", "Virgin Islands (U.S.)" }, { "WF", "Wallis and Futuna" },
		{ "EH", "Western Sahara" }, { "YE", "Yemen" }, { "ZM", "Zambia" }, { "ZW", "Zimbabwe" }
	};
}

// other networks are wifi2.ssid/wifi2.key, wifi3.*, ... in batocera.conf
static std::vector<std::string> getOtherWifiSlots()
{
	std::vector<std::string> slots;

	for (auto& key : SystemConf::getInstance()->getKeysStartingWith("wifi"))
	{
		if (!Utils::String::endsWith(key, ".ssid"))
			continue;

		std::string number = key.substr(4, key.size() - 9);
		if (!number.empty() && std::all_of(number.cbegin(), number.cend(), ::isdigit) && !SystemConf::getInstance()->get(key).empty())
			slots.push_back(key.substr(0, key.size() - 5));
	}

	// numeric order
	std::sort(slots.begin(), slots.end(), [](const std::string& a, const std::string& b) { return a.size() != b.size() ? a.size() < b.size() : a < b; });
	return slots;
}

std::string GuiNetworkSettings::getOtherWifiNetworksState()
{
	std::string state;
	for (auto& slot : getOtherWifiSlots())
		state += slot + "=" + SystemConf::getInstance()->get(slot + ".ssid") + "/" + SystemConf::getInstance()->get(slot + ".key") + "\n";

	return state;
}

// the primary wifi.ssid first, then wifi2, wifi3, ...
static std::vector<std::string> getWifiSlots()
{
	std::vector<std::string> slots = getOtherWifiSlots();
	if (!SystemConf::getInstance()->get("wifi.ssid").empty())
		slots.insert(slots.begin(), "wifi");

	return slots;
}

static std::string getFreeWifiSlot()
{
	if (SystemConf::getInstance()->get("wifi.ssid").empty())
		return "wifi";

	for (int i = 2; ; i++)
	{
		std::string slot = "wifi" + std::to_string(i);
		if (SystemConf::getInstance()->get(slot + ".ssid").empty())
			return slot;
	}
}

// renumber to wifi, wifi2, ... once a network is dropped
static void compactWifiSlots()
{
	std::vector<std::pair<std::string, std::string>> networks;
	for (auto& slot : getWifiSlots())
	{
		networks.push_back({ SystemConf::getInstance()->get(slot + ".ssid"), SystemConf::getInstance()->get(slot + ".key") });
		SystemConf::getInstance()->set(slot + ".ssid", "");
		SystemConf::getInstance()->set(slot + ".key", "");
	}

	int i = 1;
	for (auto& network : networks)
	{
		std::string slot = i == 1 ? "wifi" : "wifi" + std::to_string(i);
		SystemConf::getInstance()->set(slot + ".ssid", network.first);
		SystemConf::getInstance()->set(slot + ".key", network.second);
		i++;
	}
}

static void useWifiNetwork(Window* window, const std::string& ssid, const std::function<void()>& onComplete = {})
{
	// the script provisions connman from the saved file
	SystemConf::getInstance()->saveSystemConf();

	if (!ssid.empty() && ssid == ApiSystem::getInstance()->getConnectedWifiSsid())
	{
		if (onComplete)
			onComplete();

		window->pushGui(new GuiMsgBox(window, _("ALREADY CONNECTED")));
		return;
	}

	window->pushGui(new GuiLoading<bool>(window, _("PLEASE WAIT"),
		[ssid](auto gui) { return ApiSystem::getInstance()->connectWifi(ssid); },
		[window, ssid, onComplete](bool connected)
		{
			if (onComplete)
				onComplete();

			window->pushGui(new GuiMsgBox(window, connected ? _("CONNECTED") : Utils::String::format(_("UNABLE TO CONNECT TO '%s'").c_str(), ssid.c_str())));
		}));
}

void GuiNetworkSettings::openWifiNetworks(int cursorIndex)
{
	auto s = new GuiSettings(mWindow, _("WI-FI NETWORKS"));

	auto reopen = [this, s]
	{
		int index = s->getMenu().getCursorIndex();
		delete s;
		openWifiNetworks(index);
	};

	const std::string connectedSsid = ApiSystem::getInstance()->getConnectedWifiSsid();
	const auto slots = getWifiSlots();
	const int selectedIndex = std::max(0, std::min(cursorIndex, static_cast<int>(slots.size())));

	int index = 0;
	for (const auto& slot : slots)
	{
		const std::string ssid = SystemConf::getInstance()->get(slot + ".ssid");
		const std::string label = !connectedSsid.empty() && ssid == connectedSsid
			? ssid + " (" + _("CONNECTED") + ")"
			: ssid;

		s->getMenu().addEntry(label, true,
			[this, slot, reopen] { openWifiNetwork(slot, reopen); }, "", index++ == selectedIndex);
	}

	s->getMenu().addEntry(_("ADD A WI-FI NETWORK"), true,
		[this, reopen] { openWifiNetwork(getFreeWifiSlot(), reopen); }, "", index == selectedIndex);

	mWindow->pushGui(s);
}

void GuiNetworkSettings::openWifiNetwork(const std::string& slot, const std::function<void()>& onClose)
{
	Window* window = mWindow;
	std::string ssid = SystemConf::getInstance()->get(slot + ".ssid");

	auto s = new GuiSettings(mWindow, ssid.empty() ? _("ADD A WI-FI NETWORK") : ssid, std::string("-----"));

	s->addInputTextConfigRow(_("WI-FI SSID"), slot + ".ssid", false, false, &openWifiSettings);
	s->addInputTextConfigRow(_("WI-FI KEY"), slot + ".key", true);

	if (!ssid.empty())
	{
		s->getMenu().addButton(_("USE"), "use", [window, slot] { useWifiNetwork(window, SystemConf::getInstance()->get(slot + ".ssid")); });

		s->getMenu().addButton(_("FORGET"), "forget", [window, slot, ssid, s]
			{
				window->pushGui(new GuiMsgBox(window, Utils::String::format(_("ARE YOU SURE YOU WANT TO FORGET '%s' ?").c_str(), ssid.c_str()),
					_("YES"), [slot, s]
					{
						SystemConf::getInstance()->set(slot + ".ssid", "");
						SystemConf::getInstance()->set(slot + ".key", "");
						s->close();
					},
					_("NO"), nullptr));
			});
	}

	s->getMenu().addButton(_("BACK"), _("go back"), [s] { s->close(); });

	// a network without an SSID is dropped
	s->addSaveFunc([slot]
		{
			if (SystemConf::getInstance()->get(slot + ".ssid").empty())
			{
				SystemConf::getInstance()->set(slot + ".key", "");
				compactWifiSlots();
			}
		});

	// a new network is tried straight away, like the primary one
	bool isNew = ssid.empty();
	s->onFinalize([window, slot, isNew, onClose]
		{
			const std::string newSsid = SystemConf::getInstance()->get(slot + ".ssid");
			if (isNew && !newSsid.empty())
				useWifiNetwork(window, newSsid, onClose);
			else
				onClose();
		});

	mWindow->pushGui(s);
}