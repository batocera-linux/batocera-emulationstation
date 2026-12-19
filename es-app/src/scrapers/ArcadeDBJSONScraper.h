#pragma once
#ifndef ES_APP_SCRAPERS_ARCADE_DB_JSON_SCRAPER_H
#define ES_APP_SCRAPERS_ARCADE_DB_JSON_SCRAPER_H

#include "scrapers/Scraper.h"

namespace pugi
{
class xml_document;
}

class ArcadeDBScraper : public Scraper
{
public:
	void generateRequests(const ScraperSearchParams& params,
		std::queue<std::unique_ptr<ScraperRequest>>& requests,
		std::vector<ScraperSearchResult>& results) override;

	bool isSupportedPlatform(SystemData* system) override;
	int getThreadCount(std::string& result) override;

	const std::set<ScraperMediaSource>& getSupportedMedias() override;
};

class ArcadeDBJSONRequest : public ScraperHttpRequest
{
  public:
	// ctor for a GetGameList request
	ArcadeDBJSONRequest(std::queue<std::unique_ptr<ScraperRequest>>& requestsWrite, std::vector<ScraperSearchResult>& resultsWrite, const std::string& url, bool isManualScrape)
		: ScraperHttpRequest(resultsWrite, url, nullptr, isManualScrape), mRequestQueue(&requestsWrite)
	{
	}
	// ctor for a GetGame request
	ArcadeDBJSONRequest(std::vector<ScraperSearchResult>& resultsWrite, const std::string& url, bool isManualScrape)
		: ScraperHttpRequest(resultsWrite, url, nullptr, isManualScrape), mRequestQueue(nullptr)
	{
	}

  protected:
	// ArcadeDB answers 400 for a name it does not know
	bool isNotFound(HttpReq::Status status) override { return status == HttpReq::REQ_400_BADREQUEST || ScraperHttpRequest::isNotFound(status); }
	bool process(const std::string& response, std::vector<ScraperSearchResult>& results) override;
	bool isGameRequest() { return !mRequestQueue; }

	std::queue<std::unique_ptr<ScraperRequest>>* mRequestQueue;
};

#endif // ES_APP_SCRAPERS_ARCADE_DB_JSON_SCRAPER_H
