// Host render: the firmware's ConfigurationWebServer (src/ConfigurationWebServer.h, unchanged) with a body that
// serves no page, answering from a map the harness fills. A port of tools/web-renderer/web/web_config.cpp, with the
// same fixed values: every key the harness does not set reads "", so the firmware's own default applies.
#include "ConfigurationWebServer.h"
#include "CloudFeed.h"
#include "web_route.h"
#include "host_harness.h"
#include <map>
#include <string>

namespace web {
extern String g_cloudBase;
extern bool g_airportsRemote;
}

namespace {
std::map<std::string, std::string>& settings()
{
    static std::map<std::string, std::string> m = {
        {"data-source", "cloud"},
        {"cloud-url", "https://host.invalid"},
        {"cloud-key", "host"},
        {"logbook", "false"},
        {"lb-enabled", "false"},
        {"mqtt", "false"},
        {"ntfy-topic", ""},
        {"wx-layer", "false"},
        {"map-layer", "false"},
        {"map-names", "false"},
    };
    return m;
}
}

void ConfigurationWebServer::Initialise() { listening = false; }
bool ConfigurationWebServer::ConsumeLogbookFlushRequest() { return false; }
const String ConfigurationWebServer::GetStoredString(const char* key)
{
    auto it = settings().find(key ? key : "");
    return it == settings().end() ? String() : String(it->second);
}
bool ConfigurationWebServer::HasStoredKey(const char* key) { return settings().count(key ? key : "") > 0; }
bool ConfigurationWebServer::ConsumeConfigChanged() { return false; }
factoryreset::Tier ConfigurationWebServer::ConsumeResetTier() { return factoryreset::Tier::None; }
void ConfigurationWebServer::RequestReset(factoryreset::Tier) {}

void host_config_set(const char* key, const char* value)
{
    if (key) settings()[key] = value ? value : "";
}

void host_config_commit()
{
    web::g_cloudBase = CloudFeed::NormalizeBaseUrl(String(settings()["cloud-url"]));
    web::g_airportsRemote = false;
}
