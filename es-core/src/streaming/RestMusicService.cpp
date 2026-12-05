#include "streaming/RestMusicService.h"

#include "HttpReq.h"
#include "Log.h"
#include "utils/StringUtil.h"

#include <rapidjson/document.h>

RestMusicService::RestMusicService(const std::string& id, const std::string& name, int port, LoginType loginType)
	: mId(id), mName(name), mUrl("http://127.0.0.1:" + std::to_string(port)), mLoginType(loginType)
{
}

bool RestMusicService::request(const std::string& path, const std::string& body, std::string& content)
{
	HttpReqOptions options;
	options.quietErrors = true;
	options.useCookieManager = false;
	options.connectTimeout = 2000L;

	if (!body.empty())
	{
		options.dataToPost = body;
		options.customHeaders.push_back("Content-Type: application/json");
	}

	HttpReq req(mUrl + path, &options);
	req.wait();

	auto status = req.status();
	if (status == HttpReq::REQ_SUCCESS)
		content = req.getContent();

	return status == HttpReq::REQ_SUCCESS || status == HttpReq::REQ_400_BADREQUEST || status == HttpReq::REQ_404_NOTFOUND;
}

static std::string getString(const rapidjson::Value& value, const char* name)
{
	return value.HasMember(name) && value[name].IsString() ? value[name].GetString() : "";
}

static bool getBool(const rapidjson::Value& value, const char* name)
{
	return value.HasMember(name) && value[name].IsBool() && value[name].GetBool();
}

static int getInt(const rapidjson::Value& value, const char* name)
{
	return value.HasMember(name) && value[name].IsNumber() ? (int)value[name].GetDouble() : 0;
}

static std::string getArtists(const rapidjson::Value& track)
{
	std::vector<std::string> artists;
	if (track.HasMember("artist_names") && track["artist_names"].IsArray())
		for (auto& artist : track["artist_names"].GetArray())
			if (artist.IsString())
				artists.push_back(artist.GetString());

	return Utils::String::join(artists, ", ");
}

bool RestMusicService::pollStatus(Status& status)
{
	std::string content;
	if (!request("/status", "", content))
		return false;

	// 204 : the daemon runs but no account is linked yet
	rapidjson::Document doc;
	if (content.empty() || doc.Parse(content.c_str()).HasParseError() || !doc.IsObject())
		return true;

	status.account = getString(doc, "username");
	status.linked = !status.account.empty();

	if (doc.HasMember("track") && doc["track"].IsObject())
	{
		const auto& track = doc["track"];
		status.trackId = getString(track, "uri");
		status.trackName = getString(track, "name");
		status.trackArtist = getArtists(track);
		status.trackAlbum = getString(track, "album_name");
		status.trackTitle = status.trackArtist.empty() ? status.trackName : status.trackName + " - " + status.trackArtist;
		status.coverUrl = getString(track, "album_cover_url");
		status.positionMs = getInt(track, "position");
		status.durationMs = getInt(track, "duration");
	}

	status.paused = getBool(doc, "paused");
	status.playing = !status.trackId.empty() && !getBool(doc, "stopped") && !status.paused;
	status.unplayable = getBool(doc, "unplayable");
	status.offline = getBool(doc, "offline");
	status.live = getBool(doc, "live");
	status.context = getString(doc, "context_name");
	return true;
}

bool RestMusicService::runCommand(const Command& command)
{
	std::string path, body = "{}";

	switch (command.action)
	{
	case Action::PLAY:
		path = "/player/play";
		body = "{\"uri\":\"" + command.id + "\"}";
		break;
	case Action::PAUSE:
		path = "/player/pause";
		break;
	case Action::RESUME:
		path = "/player/resume";
		break;
	case Action::NEXT:
		path = "/player/next";
		break;
	case Action::PREVIOUS:
		path = "/player/prev";
		break;
	case Action::SKIP_TO:
		path = "/player/skipto";
		body = "{\"index\":" + std::to_string(command.value) + "}";
		break;
	case Action::VOLUME:
		path = "/player/volume";
		body = "{\"volume\":" + std::to_string(command.value) + "}";
		break;
	}

	std::string content;
	if (!request(path, body, content))
	{
		LOG(LogWarning) << "RestMusicService: " << mId << " " << path << " failed";
		return false;
	}

	return true;
}

bool RestMusicService::getPairing(Pairing& pairing)
{
	std::string content;
	if (!request("/auth/code", "", content) || content.empty())
		return false;

	rapidjson::Document doc;
	if (doc.Parse(content.c_str()).HasParseError() || !doc.IsObject())
		return false;

	pairing.url = getString(doc, "url");
	pairing.code = getString(doc, "code");
	pairing.error = getString(doc, "error");

	if (doc.HasMember("fields") && doc["fields"].IsArray())
		for (auto& field : doc["fields"].GetArray())
			if (field.IsString())
				pairing.fields.push_back(field.GetString());

	return !pairing.url.empty() || !pairing.error.empty();
}

static std::string jsonEscape(const std::string& value)
{
	std::string ret;
	for (char c : value)
	{
		if (c == '"' || c == '\\')
			ret += '\\';

		if ((unsigned char)c >= 0x20)
			ret += c;
	}
	return ret;
}

bool RestMusicService::setPairingFields(const std::vector<std::pair<std::string, std::string>>& values)
{
	std::string body;
	for (auto& value : values)
		body += std::string(body.empty() ? "{" : ",") + "\"" + jsonEscape(value.first) + "\":\"" + jsonEscape(value.second) + "\"";

	std::string content;
	return request("/auth/fields", body.empty() ? "{}" : body + "}", content);
}

std::vector<MusicPlaylist> RestMusicService::getPlaylists()
{
	std::vector<MusicPlaylist> playlists;

	for (int offset = 0; ; )
	{
		std::string content;
		if (!request("/library/playlists?limit=500&offset=" + std::to_string(offset), "", content) || content.empty())
			break;

		rapidjson::Document doc;
		if (doc.Parse(content.c_str()).HasParseError() || !doc.IsObject() || !doc.HasMember("items") || !doc["items"].IsArray())
			break;

		for (auto& item : doc["items"].GetArray())
		{
			if (!item.IsObject() || getString(item, "uri").empty())
				continue;

			MusicPlaylist playlist;
			playlist.id = getString(item, "uri");
			playlist.name = getString(item, "name");
			playlist.owner = getString(item, "owner_username");
			playlist.length = item.HasMember("length") && item["length"].IsInt() ? item["length"].GetInt() : 0;
			playlists.push_back(playlist);
		}

		int count = doc["items"].Size();
		int total = doc.HasMember("total") && doc["total"].IsInt() ? doc["total"].GetInt() : 0;
		offset += count;
		if (count == 0 || offset >= total)
			break;
	}

	return playlists;
}

std::vector<MusicTrack> RestMusicService::getQueue(int count)
{
	std::vector<MusicTrack> tracks;

	std::string content;
	if (!request("/player/queue?count=" + std::to_string(count), "", content) || content.empty())
		return tracks;

	rapidjson::Document doc;
	if (doc.Parse(content.c_str()).HasParseError() || !doc.IsObject() || !doc.HasMember("items") || !doc["items"].IsArray())
		return tracks;

	for (auto& item : doc["items"].GetArray())
	{
		if (!item.IsObject())
			continue;

		MusicTrack track;
		track.name = getString(item, "name");
		track.artist = getArtists(item);
		track.coverUrl = getString(item, "album_cover_url");
		tracks.push_back(track);
	}

	return tracks;
}

void RestMusicService::logout()
{
	std::string script = findServiceScript();
	if (!script.empty())
		runScript(script + " unlink");

	refresh();
}
