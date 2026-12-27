// A POST's reply is read without starving core 0, and never without a limit (src/HttpRequestManager.cpp, Post).
//
// WHY. Post() read its reply with HTTPClient::getString(). Over HTTPS the library's readBytes() returns at once when
// nothing has arrived, and getString() then goes round again with delay(0): core 0's idle task never runs, and nothing
// limits the wait while the connection stays open. Gaps adding up to 10 s are a Task-WDT restart.
//
// The REAL Post() and its readers, cut out by extract_post_reply.py, run here against a made-up HTTPS connection and a
// made-up clock. "Stretch" is the longest time without a delay of at least 1 ms.
//
// WHAT THIS CANNOT SEE: the board. HTTPClient below is written from arduino-esp32's HTTPClient.cpp (getString,
// writeToStream, writeToStreamDataBlock), NetworkClient::readBytes and NetworkClientSecure::read; a new core that reads
// differently isn't noticed. The wait for the reply's headers is the library's own and isn't covered.
//
//   test_post_reply      exit 0 all held; 1 a check red

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

// --- the clock ---------------------------------------------------------------
struct NeverReturns {};
static uint64_t nowUs, lastPauseUs, stretchUs;
static void Spend(uint64_t us)
{
    nowUs += us;
    if (nowUs - lastPauseUs > stretchUs) stretchUs = nowUs - lastPauseUs;
    if (nowUs > 120000000ull) throw NeverReturns();
}
static uint32_t millis() { Spend(1); return (uint32_t)(nowUs / 1000); }
static void delay(uint32_t ms)
{
    if (ms == 0) { Spend(5); return; }
    nowUs += ms * 1000ull;
    lastPauseUs = nowUs;
}

// --- just enough Arduino -----------------------------------------------------
class String {
public:
    String(const char* s = "") : s_(s) {}
    String(const std::string& s) : s_(s) {}
    void reserve(size_t) {}
    bool concat(char c) { s_ += c; return true; }
    bool concat(const char* p, unsigned int n) { s_.append(p, n); return true; }
    unsigned int length() const { return (unsigned int)s_.size(); }
    int indexOf(const char* t) const { const size_t p = s_.find(t); return p == std::string::npos ? -1 : (int)p; }
    const char* c_str() const { return s_.c_str(); }
    const std::string& std() const { return s_; }

private:
    std::string s_;
};

class Stream {
public:
    virtual ~Stream() {}
    virtual int available() = 0;
    virtual int read() = 0;
    virtual int peek() = 0;
    virtual size_t write(uint8_t) = 0;
    virtual size_t readBytes(uint8_t* buf, size_t n)
    {
        size_t k = 0;
        for (int c; k < n && (c = read()) >= 0;) buf[k++] = (uint8_t)c;
        return k;
    }
};

struct QuietSerial {
    template <class T> void print(const T&) {}
    void println(const String&) {}
};
static QuietSerial Serial;
typedef int SemaphoreHandle_t;
static const int portMAX_DELAY = 0;
static int locked;
static void xSemaphoreTake(SemaphoreHandle_t, int) { locked++; }
static void xSemaphoreGive(SemaphoreHandle_t) { locked--; }
namespace netwatch { static void RecordOutcome(bool) {} }

// --- the made-up HTTPS connection --------------------------------------------
struct Piece { uint32_t atMs; std::string bytes; };
struct Reply {
    int status; int size; bool chunked; std::vector<Piece> pieces; int closesAtMs; // -1: stays open
};

class SecureClient : public Stream {
public:
    void Load(const Reply& r) { pieces_ = r.pieces; closes_ = r.closesAtMs; next_ = 0; pos_ = 0; have_.clear(); open_ = true; }
    int available() override { Spend(10); Arrive(); return (int)(have_.size() - pos_); }
    int read() override { uint8_t b; return ReadSome(&b, 1) == 1 ? b : -1; }
    int peek() override { return available() > 0 ? (uint8_t)have_[pos_] : -1; }
    size_t write(uint8_t) override { return 0; }
    // NetworkClient::readBytes over NetworkClientSecure::read: -1, and so the end, as soon as nothing is there.
    size_t readBytes(uint8_t* buf, size_t n) override
    {
        size_t k = 0;
        while (k < n) {
            const int r = ReadSome(buf + k, n - k);
            if (r < 0) break;
            k += (size_t)r;
        }
        return k;
    }
    bool connected() { Spend(10); Arrive(); return open_; }
    void clear() { pos_ = have_.size(); }
    void stop() { open_ = false; clear(); }
    bool open_ = false;

private:
    void Arrive()
    {
        if (!open_) return;
        for (; next_ < pieces_.size() && nowUs >= pieces_[next_].atMs * 1000ull; next_++) have_ += pieces_[next_].bytes;
        if (closes_ >= 0 && nowUs >= (uint64_t)closes_ * 1000) open_ = false;
    }
    int ReadSome(uint8_t* buf, size_t n)
    {
        const int avail = available();
        if (avail <= 0) return -1;
        if ((size_t)avail < n) n = (size_t)avail;
        memcpy(buf, have_.data() + pos_, n);
        pos_ += n;
        return (int)n;
    }
    std::vector<Piece> pieces_;
    std::string have_;
    size_t next_ = 0, pos_ = 0;
    int closes_ = -1;
};

class HTTPClient {
public:
    Reply reply;
    SecureClient client;
    bool collected = false;

    void begin(const String&) { client.open_ = true; }
    void setConnectTimeout(int) {}
    void setTimeout(int) {}
    void addHeader(const String&, const String&) {}
    void collectHeaders(const char* keys[], size_t n)
    {
        collected = false;
        for (size_t i = 0; i < n; i++) collected = collected || !strcmp(keys[i], "Transfer-Encoding");
    }
    String header(const char*) { return collected && reply.chunked ? "chunked" : ""; }
    int POST(const String&) { client.Load(reply); return reply.status; }
    int getSize() { return reply.size; }
    SecureClient& getStream() { return client; }
    SecureClient* getStreamPtr() { return &client; }
    bool connected() { return client.available() > 0 || client.connected(); }
    String errorToString(int) { return "error"; }
    void end() { client.clear(); }

    String getString()
    {
        std::string out;
        if (reply.size > 0 || reply.size == -1) {
            if (!WriteTo(out) && connected()) client.stop(); // returnError()
        }
        return out;
    }

private:
    int TimedRead() // Stream::timedRead, 5 s
    {
        const uint32_t t0 = millis();
        do {
            const int c = client.read();
            if (c >= 0) return c;
        } while (millis() - t0 < 5000);
        return -1;
    }
    bool WriteTo(std::string& out)
    {
        if (!connected()) return false;
        if (!reply.chunked) { Block(out, reply.size); return true; }
        for (;;) {
            if (!connected()) return false;
            std::string line;
            for (int c; (c = TimedRead()) >= 0 && c != '\n';) line += (char)c;
            if (line.empty()) return false;
            const int n = (int)strtol(line.c_str(), nullptr, 16);
            if (n == 0) return true;
            Block(out, n);
            uint8_t end[2];
            if (client.readBytes(end, 2) != 2) return false;
            delay(0);
        }
    }
    void Block(std::string& out, int len)
    {
        uint8_t buf[1436];
        while (connected() && (len > 0 || len == -1)) {
            const size_t have = len < 0 ? (size_t)client.available() : sizeof(buf);
            if (!have) { delay(1); continue; }
            size_t n = have < sizeof(buf) ? have : sizeof(buf);
            if (len > 0 && n > (size_t)len) n = (size_t)len;
            const size_t got = client.readBytes(buf, n);
            out.append((const char*)buf, got);
            if (len > 0) len -= (int)got;
            delay(0);
        }
    }
};

struct HttpResult { bool success; int statusCode; String response; String errorMessage; };
class HttpRequestManager {
public:
    HttpResult Post(const String& url, const String& body, const std::vector<std::pair<String, String>>& headers);
    HTTPClient http_;

private:
    HTTPClient& ClientFor(const String&) { return http_; }
    String ReadBodyYielding(HTTPClient& http);
    SemaphoreHandle_t mutex = 0;
};

#include "post_reply_real.inc"

// --- the rows ----------------------------------------------------------------
static int checks = 0, failures = 0;
static void Check(bool ok, const char* id, const char* what)
{
    checks++;
    if (!ok) failures++;
    std::printf("  %s %s %s\n", ok ? "ok  " : "FAIL", id, what);
}

struct Got { bool returned, success, open; std::string body; double seconds, stretch; };

static Got Run(const char* id, const Reply& r)
{
    HttpRequestManager m;
    m.http_.reply = r;
    nowUs = lastPauseUs = stretchUs = 0;
    locked = 0;
    Got g = { true, false, false, "", 0, 0 };
    try {
        const HttpResult res = m.Post("https://made.up/", "{}", {});
        g.success = res.success && res.statusCode == r.status && locked == 0;
        g.body = res.response.std();
    } catch (const NeverReturns&) {
        g.returned = false;
    }
    g.open = m.http_.client.open_;
    g.seconds = nowUs / 1e6;
    g.stretch = stretchUs / 1e6;
    std::printf("  %s: %s after %.2f s, %u bytes, stretch %.2f s, connection %s\n", id,
                g.returned ? "returned" : "STILL WAITING", g.seconds, (unsigned)g.body.size(), g.stretch,
                g.open ? "kept" : "closed");
    return g;
}

static std::string Chunk(const std::string& s)
{
    char head[16];
    std::snprintf(head, sizeof(head), "%x\r\n", (unsigned)s.size());
    return head + s + "\r\n";
}

int main()
{
    const std::string END = "0\r\n\r\n";
    std::string body, fifth(200, 'x');
    std::vector<Piece> plain, chunked;
    for (int i = 0; i < 6; i++) {
        fifth[0] = (char)('a' + i);
        body += fifth;
        plain.push_back({ (uint32_t)i * 3000, fifth });
        // The gap falls inside a chunk: its size and first half, then 3 s later the rest.
        const std::string c = Chunk(fifth);
        chunked.push_back({ (uint32_t)i * 1500, c.substr(0, 100) });
        chunked.push_back({ (uint32_t)i * 1500 + 1500, c.substr(100) });
    }
    chunked.push_back({ 9000, END });

    Got g = Run("R1 length known, 5 gaps of 3 s", { 200, (int)body.size(), false, plain, -1 });
    Check(g.returned && g.success && g.body == body && g.open, "T1", "the whole reply, the connection kept");
    Check(g.stretch < 0.05, "T2", "never 50 ms without a pause");

    for (Piece& p : chunked) p.atMs = p.atMs * 5 / 3; // the same 15 s
    g = Run("R2 chunked, gaps inside the chunks, 15 s", { 200, -1, true, chunked, -1 });
    Check(g.returned && g.success && g.body == body && g.open, "T3", "the whole reply, unpacked, the connection kept");
    Check(g.stretch < 0.05, "T4", "never 50 ms without a pause");

    g = Run("R3 an empty reply", { 200, 0, false, {}, -1 });
    Check(g.returned && g.success && g.body.empty() && g.open && g.seconds < 0.1, "T5", "nothing, at once, the connection kept");

    g = Run("R4 chunked, open after the end", { 200, -1, true, { { 0, Chunk(body) + END } }, -1 });
    Check(g.returned && g.success && g.body == body && g.open && g.seconds < 0.2, "T6", "whole, at once, the connection kept");

    g = Run("R5 ended by closing", { 200, -1, false, { { 0, body } }, 500 });
    Check(g.returned && g.success && g.body == body && g.seconds < 1, "T7", "whole, soon after it closes");

    g = Run("R6 stops half-way, stays open", { 200, (int)body.size(), false, { { 0, body.substr(0, 600) } }, -1 });
    Check(g.returned && g.success && g.seconds < 9, "T8", "ends after 8 s of silence; the status stays what it was");
    Check(!g.open, "T9", "the connection is closed: its late bytes can't reach the next request");

    std::vector<Piece> drip;
    for (uint32_t i = 0; i < 200; i++) drip.push_back({ i * 1000, "x" });
    g = Run("R7 a byte a second, without end", { 200, 100000, false, drip, -1 });
    Check(g.returned && g.success && g.seconds < 22 && !g.open, "T10", "ends after 20 s, the connection closed");
    for (Piece& p : drip) p.bytes = "1\r\nx\r\n";
    g = Run("R7b the same, chunked", { 200, -1, true, drip, -1 });
    Check(g.returned && g.success && g.seconds < 22 && !g.open, "T11", "ends after 20 s, the connection closed");

    g = Run("R6b no end mark, stops half-way, stays open", { 200, -1, false, { { 0, body.substr(0, 600) } }, -1 });
    Check(g.returned && g.success && g.seconds < 9 && !g.open, "T15", "ends after 8 s of silence, the connection closed");

    g = Run("R8b no end mark, 1,000,000 bytes", { 200, -1, false, { { 0, std::string(1000000, 'x') } }, -1 });
    Check(g.returned && g.success && g.body.size() == 64 * 1024 && !g.open, "T16", "64 KB kept, the connection closed");

    g = Run("R8 1,000,000 bytes", { 200, 1000000, false, { { 0, std::string(1000000, 'x') } }, -1 });
    Check(g.returned && g.success && g.body.size() == 64 * 1024 && !g.open, "T12", "64 KB kept, the connection closed");

    // Made-up answers in the shapes of the three that matter: the leaderboard's, ntfy's, OpenSky's sign-in.
    const std::string answers[] = {
        "{\"ok\":true,\"rank\":7,\"total\":120,\"points\":4321,\"seasonRank\":3,\"seasonPoints\":210,\"name\":\"Made Up\"}",
        "{\"id\":\"madeup\",\"time\":1765000000,\"event\":\"message\",\"topic\":\"made-up\",\"message\":\"" + std::string(400, 'm') + "\"}",
        "{\"access_token\":\"" + std::string(1700, 't') + "\",\"expires_in\":1800,\"token_type\":\"Bearer\"}",
    };
    bool known = true, pieces = true;
    for (const std::string& a : answers) {
        g = Run("R9 length known", { 200, (int)a.size(), false, { { 40, a } }, -1 });
        known = known && g.returned && g.success && g.body == a && g.open && g.seconds < 0.3;
        const size_t half = a.size() / 2;
        g = Run("R9 chunked", { 200, -1, true, { { 40, Chunk(a.substr(0, half)) }, { 80, Chunk(a.substr(half)) + END } }, -1 });
        pieces = pieces && g.returned && g.success && g.body == a && g.open && g.seconds < 0.3;
    }
    Check(known, "T13", "leaderboard, alert and sign-in answers, length known: every byte, the connection kept");
    Check(pieces, "T14", "the same three, chunked: every byte, the connection kept");

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
