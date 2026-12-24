// A "%" in a saved text box, served through the library's placeholder processing (include/HtmlEscape.h;
// docs/config-percent.md). Rows H0 to H4, one line each, so test/host/sabotage_config_percent.py can require exactly the
// sabotaged rows to go red.
//
//   test_config_percent.exe <src/ConfigurationWebServer.cpp>      exit 0 all pass, 1 a check failed, 2 the rig
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "HtmlEscape.h"

static int checks = 0, failures = 0;
static void row(bool ok, const char* id, const char* what)
{
    ++checks;
    if (!ok) ++failures;
    std::printf("  %s  %s %s\n", ok ? "ok  " : "FAIL", id, what);
}

// ---- ESPAsyncWebServer 3.11.1, AsyncAbstractResponse, transcribed (WebResponses.cpp; TEMPLATE_PARAM_NAME_LENGTH 32) ----
class Response
{
  public:
    Response(const std::string& page, std::function<std::string(const std::string&)> cb) : page_(page), callback_(cb) {}

    std::string Serve(size_t window)
    {
        std::string out;
        std::vector<uint8_t> buf(window);
        for (;;) {
            const size_t n = Fill(buf.data(), window);
            if (n == 0) return out;
            out.append(reinterpret_cast<char*>(buf.data()), n);
        }
    }

  private:
    static const size_t NAME_MAX = 32;
    std::string page_;
    size_t at_ = 0;
    std::vector<uint8_t> cache_;
    std::function<std::string(const std::string&)> callback_;

    size_t Read(uint8_t* data, size_t len)   // _readDataFromCacheOrContent
    {
        const size_t fromCache = std::min(len, cache_.size());
        if (fromCache) {
            std::memcpy(data, cache_.data(), fromCache);
            cache_.erase(cache_.begin(), cache_.begin() + fromCache);
        }
        const size_t fromPage = std::min(len - fromCache, page_.size() - at_);
        if (fromPage) std::memcpy(data + fromCache, page_.data() + at_, fromPage);
        at_ += fromPage;
        return fromCache + fromPage;
    }

    static uint8_t* Find(uint8_t* p, size_t n) { return static_cast<uint8_t*>(std::memchr(p, '%', n)); }

    size_t Fill(uint8_t* data, size_t len)   // _fillBufferAndProcessTemplates
    {
        const size_t originalLen = len;
        len = Read(data, len);
        uint8_t* start = data;
        while (start < &data[len] && (start = Find(start, &data[len - 1] - start + 1))) {
            uint8_t* end = start < &data[len - 1] ? Find(start + 1, &data[len - 1] - start) : nullptr;
            uint8_t buf[NAME_MAX + 1];
            std::string name;
            if (end) {
                const size_t n = std::min(sizeof(buf) - 1, static_cast<size_t>(end - start - 1));
                if (n) {
                    name.assign(reinterpret_cast<char*>(start + 1), n);
                    name = name.c_str();
                } else {   // "%%" is one percent sign
                    std::memmove(end, end + 1, &data[len] - end - 1);
                    len += Read(&data[len - 1], 1) - 1;
                    ++start;
                }
            } else if (static_cast<size_t>(&data[len - 1] - start + 1) < NAME_MAX + 2) {
                const size_t have = &data[len - 1] - start;
                std::memcpy(buf, start + 1, have);
                const size_t more = Read(buf + have, NAME_MAX + 2 - (have + 1));
                if (more) {
                    end = Find(buf + have, more);
                    if (end) {
                        *end = 0;
                        name = reinterpret_cast<char*>(buf);
                        cache_.insert(cache_.begin(), end + 1, buf + have + more);
                        end = &data[len - 1];
                    } else {
                        cache_.insert(cache_.begin(), buf + have, buf + have + more);
                        ++start;
                    }
                } else {
                    ++start;
                }
            } else {
                ++start;
            }
            if (name.empty()) continue;
            const std::string value = callback_(name);
            const size_t copied = std::min(value.size(), static_cast<size_t>(&data[originalLen - 1] - start + 1));
            if (end + 1 < start + copied && originalLen - (start + copied - end - 1) < len) {
                cache_.insert(cache_.begin(), &data[originalLen - (start + copied - end - 1)], &data[len]);
                std::memmove(start + copied, end + 1, &data[originalLen] - start - copied);
                len = originalLen;
            } else if (end + 1 != start + copied) {
                std::memmove(start + copied, end + 1, &data[len] - end - 1);
            }
            std::memcpy(start, value.data(), copied);
            if (copied < value.size()) {
                cache_.insert(cache_.begin(), value.begin() + copied, value.end());
            } else if (start + copied < end + 1) {
                const size_t freed = end + 1 - start - copied;
                len += Read(&data[len - freed], originalLen - len + freed) - freed;
            } else {
                len = std::min(len + (start + copied - end - 1), originalLen);
            }
        }
        return len;
    }
};
// ---- end of the transcription ----

// The free-text boxes of the radar page: the placeholder each one is served through.
static const char* const BOXES[] = {"LOC0_NAME", "LOC1_NAME", "LOC2_NAME", "OPENSKY_ID", "CLOUD_URL", "LOCAL_URL",
                                    "WATCHLIST", "NTFY_TOPIC", "FOLLOW", "LB_NAME", "MQTT_HOST", "MQTT_USER", "MQTT_BASE"};

static std::string page;

static std::string Value(const std::string& name, const std::string& box, const std::string& served)
{
    return name == box ? served : std::string("v");
}

// The page with each placeholder replaced once, and nothing scanned twice: what the owner should get.
static std::string Once(const std::string& box, const std::string& served)
{
    std::string out;
    size_t at = 0;
    for (;;) {
        const size_t a = page.find('%', at);
        if (a == std::string::npos) return out + page.substr(at);
        const size_t b = page.find('%', a + 1);
        out += page.substr(at, a - at) + Value(page.substr(a + 1, b - a - 1), box, served);
        at = b + 1;
    }
}

static bool Whole(const char* typed)
{
    const std::string served = HtmlEscape(String(typed)).c_str();
    for (const char* box : BOXES) {
        const std::string want = Once(box, served);
        for (size_t window = 993; window <= 1016; ++window) {
            Response r(page, [&](const std::string& name) { return Value(name, box, served); });
            if (r.Serve(window) != want) {
                std::printf("        %s = \"%s\" is damaged at a %u byte buffer\n", box, typed, static_cast<unsigned>(window));
                return false;
            }
        }
    }
    return true;
}

// What a browser makes of the entities HtmlEscape writes.
static std::string Decode(const std::string& s)
{
    static const std::map<std::string, char> NAMED = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}};
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const size_t end = s[i] == '&' ? s.find(';', i) : std::string::npos;
        if (end == std::string::npos) { out += s[i]; continue; }
        const std::string e = s.substr(i, end - i + 1);
        const auto n = NAMED.find(e);
        if (n != NAMED.end()) out += n->second;
        else if (e.compare(0, 2, "&#") == 0) out += static_cast<char>(std::stoi(e.substr(2)));
        else { out += s[i]; continue; }
        i = end;
    }
    return out;
}

static bool RoundTrip(const char* typed) { return Decode(HtmlEscape(String(typed)).c_str()) == typed; }

int main(int argc, char** argv)
{
    std::ifstream f(argc > 1 ? argv[1] : "", std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string src = ss.str(), open = "static const char CONFIG_HTML[] PROGMEM = R\"(";
    const size_t a = src.find(open), b = a == std::string::npos ? a : src.find(")\";", a);
    if (b == std::string::npos) {
        std::printf("RIG: the settings page was not found in the source given\n");
        return 2;
    }
    page = src.substr(a + open.size(), b - a - open.size());
    for (const char* box : BOXES) {
        if (page.find("%" + std::string(box) + "%") == std::string::npos) {
            std::printf("RIG: the page has no box served through %s\n", box);
            return 2;
        }
    }

    row(Whole("Redmond cabin"), "H0", "CONTROL: no percent sign anywhere, the page is whole");
    row(Whole("50% cabin"), "H1", "one percent sign: the page is whole");
    row(Whole("100% A 50% B") && Whole("a%20b%20c"), "H2", "two percent signs: the page is whole");
    row(Whole("%RADIUS%"), "H3", "a value that spells a placeholder: the page is whole");
    row(RoundTrip("& < > \" ' % 100%") && RoundTrip("&#37; &amp;"), "H4", "the browser gets back what was typed");

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
