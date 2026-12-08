#pragma once
// Host render: the harness's own declarations, shared by its files (tools/host-render/host/).
#include <cstdint>
#include <cstdio>

namespace host {
struct NetStats { unsigned blips = 0, enrich = 0, local404 = 0, posts = 0; };
extern NetStats g_net;          // host_http.cpp
extern uint64_t g_nowUs;        // host_platform.cpp: virtual time since boot
extern long g_epochAtBoot;      // host_platform.cpp: the wall clock at boot
extern FILE* g_log;             // host_platform.cpp: the firmware's Serial
double NowMs();
void Advance(uint64_t us);
}

void host_config_set(const char* key, const char* value);   // host_config.cpp
void host_config_commit();
