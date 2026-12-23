#pragma once
/* test_reset_join.cpp's stand-in for include/WifiKeepEsp.h: it counts, so J6 can see that the driver was put on flash
 * before the credentials were forgotten. The real one asks the Wi-Fi driver. */
namespace wifikeep
{
    inline int& BeforeForgetCalls()
    {
        static int n = 0;
        return n;
    }
    inline void BeforeForget() { ++BeforeForgetCalls(); }
}
