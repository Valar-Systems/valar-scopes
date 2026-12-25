#pragma once
/* What src/Logbook.cpp needs of Arduino, so the shipping file itself is compiled and graded on the host
 * (test_logbook.cpp). Not on the shared include path: one binary asks for it by name.
 *
 * WHAT IT CANNOT SHOW: a failure inside Arduino's own String. This one never runs out of memory. The memory that is refused
 * here is what the logbook asks for by name (heap_caps_malloc), which is everything a saved store passes through. */
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

class String
{
  public:
    String() {}
    String(const char* s) : s_(s ? s : "") {}
    String(const std::string& s) : s_(s) {}
    explicit String(int v) : s_(std::to_string(v)) {}
    explicit String(unsigned int v) : s_(std::to_string(v)) {}
    explicit String(long v) : s_(std::to_string(v)) {}
    explicit String(unsigned long v) : s_(std::to_string(v)) {}
    explicit String(float v, unsigned int places = 2) { char b[64]; snprintf(b, sizeof b, "%.*f", (int)places, (double)v); s_ = b; }

    void reserve(size_t n) { s_.reserve(n); }
    unsigned int length() const { return (unsigned int)s_.length(); }
    const char* c_str() const { return s_.c_str(); }
    bool isEmpty() const { return s_.empty(); }
    char operator[](unsigned int i) const { return i < length() ? s_[i] : '\0'; }
    String& operator+=(char c) { s_ += c; return *this; }
    String& operator+=(const char* c) { s_ += c; return *this; }
    String& operator+=(const String& o) { s_ += o.s_; return *this; }
    bool operator==(const String& o) const { return s_ == o.s_; }
    bool operator<(const String& o) const { return s_ < o.s_; }   // bytes, unsigned: as Arduino's strcmp
    String substring(unsigned int from, unsigned int to) const { return from >= length() || from >= to ? String() : String(s_.substr(from, to - from)); }
    String substring(unsigned int from) const { return substring(from, length()); }
    int indexOf(char c, unsigned int from = 0) const { const size_t p = s_.find(c, from); return p == std::string::npos ? -1 : (int)p; }
    bool startsWith(const String& p) const { return s_.compare(0, p.s_.length(), p.s_) == 0; }
    void remove(unsigned int at, unsigned int n) { if (at < length()) s_.erase(at, n); }
    long toInt() const { return atol(s_.c_str()); }
    float toFloat() const { return (float)atof(s_.c_str()); }
    void toUpperCase() { for (char& c : s_) c = (char)std::toupper((unsigned char)c); }
    void trim()
    {
        size_t b = 0, e = s_.length();
        while (b < e && std::isspace((unsigned char)s_[b])) ++b;
        while (e > b && std::isspace((unsigned char)s_[e - 1])) --e;
        s_ = s_.substr(b, e - b);
    }

  private:
    std::string s_;
};
inline String operator+(const String& a, const String& b) { String r(a); r += b; return r; }
inline String operator+(const String& a, char b) { String r(a); r += b; return r; }

struct FakeSerial {
    int printf(const char*, ...) { return 0; }
    void println(const char*) {}
};
extern FakeSerial Serial;
unsigned long millis();
inline char* dtostrf(double v, signed char width, unsigned char places, char* out) { std::sprintf(out, "%*.*f", (int)width, (int)places, v); return out; }

// The day the book writes down, fixed: 20444 days after 1970.
inline time_t FakeTime(time_t* t) { const time_t v = 20444L * 86400L + 5000L; if (t) *t = v; return v; }
#define time(t) FakeTime(t)
#ifdef _WIN32
inline struct tm* FakeGmtime(const time_t* t, struct tm* out) { *out = *gmtime(t); return out; }   // MinGW has no gmtime_r
#define gmtime_r(t, out) FakeGmtime(t, out)
#endif
