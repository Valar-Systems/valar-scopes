#pragma once
/* The parts of the Arduino core's Preferences that include/CheckedPrefs.h builds on, over the made-up store in nvs.h.
 * The three protected members have the names and types of the core's own class (libraries/Preferences/src/Preferences.h,
 * arduino-esp32 3.3.9), because CheckedPrefs uses them. putString here is the CORE's, kept as the control: its return
 * value is the length, so an empty value that was stored looks refused. */
#include <nvs.h>

#include <cstdarg>
#include <cstdio>
#include <string>

struct FakeSerial {
    std::string said;
    int printf(const char* f, ...)
    {
        char b[256];
        va_list a;
        va_start(a, f);
        const int n = vsnprintf(b, sizeof b, f, a);
        va_end(a);
        said += b;
        return n;
    }
};
inline FakeSerial& TheSerial() { static FakeSerial s; return s; }
#define Serial TheSerial()

class Preferences
{
  protected:
    uint32_t _handle = 0;
    bool _started = false;
    bool _readOnly = false;

  public:
    bool begin(const char*, bool readOnly = false)
    {
        if (!fakenvs::The().opens) return false;
        _handle = fakenvs::kHandle;
        _readOnly = readOnly;
        return _started = true;
    }
    void end() { _started = false; _handle = 0; }
    size_t putString(const char* key, const String& value)
    {
        if (!_started || _readOnly) return 0;
        return nvs_set_str(_handle, key, value.c_str()) == ESP_OK ? value.length() : 0;
    }
    // The core's two reads, as CheckedPrefs::putPair uses them: whether a key is stored, and its text (the default when not).
    bool isKey(const char* key) { return _started && fakenvs::The().kv.count(key) == 1; }
    String getString(const char* key, const String& defaultValue = String())
    {
        const std::map<std::string, std::string>::const_iterator i = fakenvs::The().kv.find(key);
        return (_started && i != fakenvs::The().kv.end()) ? String(i->second) : defaultValue;
    }
};
