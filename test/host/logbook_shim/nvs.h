#pragma once
#include <Preferences.h>
#include <cstddef>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NVS_NOT_FOUND 0x1102
typedef uint32_t nvs_handle_t;
typedef enum { NVS_READONLY, NVS_READWRITE } nvs_open_mode_t;
typedef int nvs_type_t;
inline esp_err_t nvs_open(const char*, nvs_open_mode_t, nvs_handle_t* h) { *h = 1; return fakebook::The().neverSaved ? ESP_ERR_NVS_NOT_FOUND : fakebook::The().beginFails ? ESP_FAIL : ESP_OK; }
inline void nvs_close(nvs_handle_t) {}
inline esp_err_t nvs_find_key(nvs_handle_t, const char* k, nvs_type_t*)
{
    return fakebook::The().hidden == k ? ESP_FAIL : fakebook::The().kv.count(k) != 0 ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}
typedef struct { size_t used_entries, free_entries, available_entries, total_entries, namespace_count; } nvs_stats_t;
inline esp_err_t nvs_get_stats(const char*, nvs_stats_t* s) { *s = nvs_stats_t{646, 2000, 1874, 2646, 3}; return ESP_OK; }
