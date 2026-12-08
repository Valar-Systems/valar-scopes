// Host render: the firmware's HttpRequestManager (src/HttpRequestManager.h, unchanged) with a body that answers
// from the fixture scene (host_scene.cpp) instead of a network. A port of tools/web-renderer/web/web_http.cpp: the
// same routing (web_route.h: only /blips and /enrich are answered; everything else, and every Post, is a local 404
// with no request), and the same parse. There is no network on this path at all.
#include "HttpRequestManager.h"
#include "web_route.h"
#include "host_scene.h"
#include "host_harness.h"
#include <freertos/task.h>
#include <string>

namespace web {
String g_cloudBase;
bool g_airportsRemote = false;
std::string g_apiBase;
}
namespace host { NetStats g_net; }

namespace {
// HttpRequestManager::BuildQueryString, transcribed as web_http.cpp does: the real file needs the ESP32 client.
String Query(const std::vector<std::pair<String, String>>& params)
{
    if (params.empty()) return "";
    String q = "?";
    bool first = true;
    for (const auto& [k, v] : params) {
        if (!first) q += "&";
        q += k + "=" + v;
        first = false;
    }
    return q;
}

HttpResult Answer(int status)
{
    HttpResult r{};
    r.success = status >= 200 && status < 300;
    r.statusCode = status;
    r.errorMessage = r.success ? String() : (String("host: HTTP ") + status);
    return r;
}

// The fixture's answer for a path under the cloud base, or 404.
int Serve(const std::string& path, std::string& body)
{
    const double nowS = host::NowMs() / 1000.0;
    if (webroute::IsBlips(path)) {
        host::g_net.blips++;
        body = scene::Blips(host::g_epochAtBoot + (long)nowS, nowS);
        return 200;
    }
    const std::string pre = webroute::kEnrich;
    if (path.rfind(pre, 0) == 0) {
        host::g_net.enrich++;
        std::string hex = path.substr(pre.size());
        const size_t q = hex.find('?');
        if (q != std::string::npos) hex.resize(q);
        return scene::Enrich(hex, body) ? 200 : 404;
    }
    host::g_net.local404++;
    return 404;
}
}

String HttpRequestManager::BuildQueryString(const std::vector<std::pair<String, String>>& params) const { return Query(params); }
String HttpRequestManager::ReadBodyYielding(HTTPClient&) { return String(); }

HttpResult HttpRequestManager::GetJsonImpl(const String& url, JsonDocument& doc, const JsonDocument* filter,
                                           const std::vector<std::pair<String, String>>& params,
                                           const std::vector<std::pair<String, String>>&)
{
    if (web::g_cloudBase.isEmpty() || !url.startsWith(web::g_cloudBase)) { host::g_net.local404++; return Answer(404); }
    const String path = url.substring(web::g_cloudBase.length());
    if (!webroute::Forwarded(path.str(), web::g_airportsRemote)) { host::g_net.local404++; return Answer(404); }
    std::string body;
    const int status = Serve((path + Query(params)).str(), body);
    HttpResult r = Answer(status);
    r.bodyBytes = body.size();
    if (r.success) {
        DeserializationError err = filter ? deserializeJson(doc, body, DeserializationOption::Filter(*filter))
                                          : deserializeJson(doc, body);
        if (err) { r.success = false; r.errorMessage = String("JSON: ") + err.c_str(); }
    }
    return r;
}

HttpResult HttpRequestManager::GetJson(const String& url, JsonDocument& doc,
                                       const std::vector<std::pair<String, String>>& params,
                                       const std::vector<std::pair<String, String>>& headers)
{
    return GetJsonImpl(url, doc, nullptr, params, headers);
}
HttpResult HttpRequestManager::GetJson(const String& url, JsonDocument& doc, const JsonDocument& filter,
                                       const std::vector<std::pair<String, String>>& params,
                                       const std::vector<std::pair<String, String>>& headers)
{
    return GetJsonImpl(url, doc, &filter, params, headers);
}
HttpResult HttpRequestManager::Get(const String&, const std::vector<std::pair<String, String>>&,
                                   const std::vector<std::pair<String, String>>&)
{
    host::g_net.local404++;
    return Answer(404);
}
HttpResult HttpRequestManager::GetBytes(const String&, const std::vector<std::pair<String, String>>&,
                                        const std::vector<std::pair<String, String>>&, uint8_t*, size_t, size_t& len,
                                        String& etag, String& maxAge)
{
    len = 0;
    etag = String();
    maxAge = String();
    return Answer(0);
}
HttpResult HttpRequestManager::Post(const String&, const String&, const std::vector<std::pair<String, String>>&)
{
    host::g_net.posts++;
    return Answer(404);
}
HttpResult HttpRequestManager::GetSecure(const String&, const char*, const std::vector<std::pair<String, String>>&)
{
    host::g_net.local404++;
    return Answer(404);
}
void HttpRequestManager::ReleaseTlsLocked() {}
