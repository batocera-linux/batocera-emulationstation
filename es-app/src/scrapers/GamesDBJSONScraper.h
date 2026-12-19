#pragma once
#ifndef ES_APP_SCRAPERS_GAMES_DB_JSON_SCRAPER_H
#define ES_APP_SCRAPERS_GAMES_DB_JSON_SCRAPER_H

#include "EmulationStation.h"

#ifdef GAMESDB_APIKEY

#include "scrapers/Scraper.h"

namespace pugi
{
class xml_document;
}

class TheGamesDBScraper : public Scraper
{
public:
	void generateRequests(const ScraperSearchParams& params,
		std::queue<std::unique_ptr<ScraperRequest>>& requests,
		std::vector<ScraperSearchResult>& results) override;

	bool isSupportedPlatform(SystemData* system) override;
	const std::set<ScraperMediaSource>& getSupportedMedias() override;
};

class TheGamesDBJSONRequest : public ScraperHttpRequest
{
  public:
	// ctor for a GetGameList request
	TheGamesDBJSONRequest(std::queue<std::unique_ptr<ScraperRequest>>& requestsWrite,
		std::vector<ScraperSearchResult>& resultsWrite, const std::string& url, bool isManualScrape)
		: ScraperHttpRequest(resultsWrite, url, nullptr, isManualScrape), mRequestQueue(&requestsWrite)
	{
	}
	// ctor for a GetGame request
	TheGamesDBJSONRequest(std::vector<ScraperSearchResult>& resultsWrite, const std::string& url, bool isManualScrape)
		: ScraperHttpRequest(resultsWrite, url, nullptr, isManualScrape), mRequestQueue(nullptr)
	{
	}

  protected:
	void preProcess(const std::string& response) override;
	bool process(const std::string& response, std::vector<ScraperSearchResult>& results) override;
	bool isGameRequest() { return !mRequestQueue; }

	std::queue<std::unique_ptr<ScraperRequest>>* mRequestQueue;
};

#endif
#endif // ES_APP_SCRAPERS_GAMES_DB_JSON_SCRAPER_H
