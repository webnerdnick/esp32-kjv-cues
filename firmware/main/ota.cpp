#include "ota.h"

#include <cstdio>
#include <cstring>
#include <mutex>

#include "cJSON.h"
#include "sdkconfig.h"
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_image_format.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"
#include "soniox.h"

static const char *TAG = "ota";

namespace {

// One manifest per board. The 1.8 keeps the original name, so devices on
// older versions still find their updates.
#if CONFIG_KJV_BOARD_AMOLED_2_06
constexpr const char *kManifestUrl =
    "https://github.com/webnerdnick/esp32-kjv-cues/releases/latest/download/manifest-2_06.json";
#else
constexpr const char *kManifestUrl =
    "https://github.com/webnerdnick/esp32-kjv-cues/releases/latest/download/manifest.json";
#endif
// "kjv_cues" (1.8) or "kjv_cues_2_06": a download must match the board.
const char *const kProject = esp_app_get_description()->project_name;
constexpr size_t kMaxManifest = 4096;
constexpr size_t kChunk = 4096;

std::mutex g_mu;
OtaInfo g_info;            // guarded by g_mu
std::string g_app_url;     // from the manifest; guarded by g_mu
int g_app_size = 0;        // guarded by g_mu
std::string g_app_sha256;  // hex; guarded by g_mu
bool g_busy = false;       // guarded by g_mu

void set(OtaState s, const std::string &message = {})
{
    std::lock_guard<std::mutex> lock(g_mu);
    g_info.state = s;
    g_info.message = message;
}

void fail(const std::string &message)
{
    ESP_LOGE(TAG, "%s", message.c_str());
    set(OtaState::Failed, message);
}

// "v1.2.3..." -> 10203; anything else (a dev build with no tag) -> 0.
long version_number(const char *v)
{
    int a = 0, b = 0, c = 0;
    if (*v == 'v' || *v == 'V') v++;
    if (sscanf(v, "%d.%d.%d", &a, &b, &c) != 3) return 0;
    return a * 1000000L + b * 1000L + c;
}

// Open `url`, following GitHub's redirects to its download host. Returns
// the open client positioned at the body, or null.
esp_http_client_handle_t open_url(const char *url, int64_t *length)
{
    esp_http_client_config_t cfg = {};
    cfg.url = url;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.timeout_ms = 15000;
    cfg.buffer_size = 4096;
    cfg.buffer_size_tx = 4096;  // signed download URLs are long
    cfg.user_agent = "kjv-cues-esp32";
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    for (int hop = 0; hop < 5; hop++) {
        if (esp_http_client_open(c, 0) != ESP_OK) break;
        const int64_t len = esp_http_client_fetch_headers(c);
        const int status = esp_http_client_get_status_code(c);
        if (status == 200) {
            *length = len;
            return c;
        }
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            esp_http_client_flush_response(c, nullptr);
            esp_http_client_set_redirection(c);
            esp_http_client_close(c);
            continue;
        }
        ESP_LOGW(TAG, "HTTP %d", status);
        break;
    }
    esp_http_client_cleanup(c);
    return nullptr;
}

void check_task(void *)
{
    set(OtaState::Checking);
    int64_t len = 0;
    esp_http_client_handle_t c = open_url(kManifestUrl, &len);
    if (!c) {
        fail("Couldn't reach GitHub");
    } else {
        std::string body;
        char buf[512];
        int n;
        while (body.size() < kMaxManifest && (n = esp_http_client_read(c, buf, sizeof(buf))) > 0) {
            body.append(buf, n);
        }
        esp_http_client_close(c);
        esp_http_client_cleanup(c);

        cJSON *m = cJSON_ParseWithLength(body.data(), body.size());
        const cJSON *ver = cJSON_GetObjectItem(m, "version");
        const cJSON *project = cJSON_GetObjectItem(m, "project");
        const cJSON *app = cJSON_GetObjectItem(m, "app");
        const cJSON *url = cJSON_GetObjectItem(app, "url");
        const cJSON *size = cJSON_GetObjectItem(app, "size");
        const cJSON *sha = cJSON_GetObjectItem(app, "sha256");
        if (!cJSON_IsString(ver) || !cJSON_IsString(project) || strcmp(project->valuestring, kProject) != 0 ||
            !cJSON_IsString(url) || !cJSON_IsNumber(size) || !cJSON_IsString(sha) ||
            strlen(sha->valuestring) != 64) {
            fail("The release's manifest isn't usable");
        } else {
            const long latest = version_number(ver->valuestring);
            const long running = version_number(ota_running_version());
            ESP_LOGI(TAG, "latest %s, running %s", ver->valuestring, ota_running_version());
            std::lock_guard<std::mutex> lock(g_mu);
            g_info.latest = ver->valuestring;
            g_app_url = url->valuestring;
            g_app_size = size->valueint;
            g_app_sha256 = sha->valuestring;
            g_info.state = latest > running ? OtaState::Available : OtaState::UpToDate;
            g_info.message.clear();
        }
        cJSON_Delete(m);
    }
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_busy = false;
    }
    vTaskDelete(nullptr);
}

std::string hex(const uint8_t *d, size_t n)
{
    static const char *k = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) {
        s += k[d[i] >> 4];
        s += k[d[i] & 15];
    }
    return s;
}

// The app description sits right after the image and first segment headers.
bool is_our_project(const uint8_t *start, size_t n)
{
    const size_t at = sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t);
    if (n < at + sizeof(esp_app_desc_t)) return false;
    esp_app_desc_t desc;
    memcpy(&desc, start + at, sizeof(desc));
    return desc.magic_word == ESP_APP_DESC_MAGIC_WORD && strncmp(desc.project_name, kProject, sizeof(desc.project_name)) == 0;
}

void install_task(void *)
{
    std::string url, want_sha;
    int want_size;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        url = g_app_url;
        want_sha = g_app_sha256;
        want_size = g_app_size;
        g_info.state = OtaState::Downloading;
        g_info.percent = 0;
        g_info.message.clear();
    }
    soniox_set_listening(false);  // one TLS session at a time, and no half-transcribed sentences

    const esp_partition_t *target = esp_ota_get_next_update_partition(nullptr);
    uint8_t *buf = static_cast<uint8_t *>(heap_caps_malloc(kChunk, MALLOC_CAP_SPIRAM));
    int64_t len = 0;
    esp_http_client_handle_t c = target && buf ? open_url(url.c_str(), &len) : nullptr;
    esp_ota_handle_t ota = 0;
    bool begun = false;
    std::string error;
    int got = 0;
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);

    if (!c) {
        error = "Couldn't download the update";
    } else if (want_size <= 0 || want_size > (int)target->size || (len > 0 && len != want_size)) {
        error = "The update is the wrong size";
    } else if (esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &ota) != ESP_OK) {
        error = "Couldn't prepare the flash";
    } else {
        begun = true;
        ESP_LOGI(TAG, "downloading %d bytes into %s", want_size, target->label);
        while (got < want_size) {
            const int n = esp_http_client_read(c, reinterpret_cast<char *>(buf), kChunk);
            if (n <= 0) {
                error = "The download was interrupted";
                break;
            }
            if (got == 0 && !is_our_project(buf, n)) {
                error = "That isn't KJV Cues firmware";
                break;
            }
            if (got + n > want_size) {
                error = "The update is the wrong size";
                break;
            }
            mbedtls_sha256_update(&sha, buf, n);
            if (esp_ota_write(ota, buf, n) != ESP_OK) {
                error = "Couldn't write the update";
                break;
            }
            got += n;
            std::lock_guard<std::mutex> lock(g_mu);
            g_info.percent = (int)(100LL * got / want_size);
        }
    }
    if (c) {
        esp_http_client_close(c);
        esp_http_client_cleanup(c);
    }
    heap_caps_free(buf);
    uint8_t digest[32];
    mbedtls_sha256_finish(&sha, digest);
    mbedtls_sha256_free(&sha);

    if (error.empty() && hex(digest, sizeof(digest)) != want_sha) error = "The update failed its checksum";
    if (!error.empty()) {
        if (begun) esp_ota_abort(ota);
    } else if (esp_ota_end(ota) != ESP_OK) {  // also checks the image itself
        error = "The update didn't verify";
    } else if (esp_ota_set_boot_partition(target) != ESP_OK) {
        error = "Couldn't switch to the update";
    }
    if (!error.empty()) {
        fail(error);
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_busy = false;
        }
        vTaskDelete(nullptr);
        return;
    }
    ESP_LOGI(TAG, "update written and verified; restarting");
    set(OtaState::Restarting);
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();
}

bool start(TaskFunction_t fn, const char *name)
{
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_busy) return false;
        g_busy = true;
    }
    if (xTaskCreatePinnedToCore(fn, name, 8192, nullptr, 4, nullptr, 0) != pdPASS) {
        std::lock_guard<std::mutex> lock(g_mu);
        g_busy = false;
        return false;
    }
    return true;
}

}  // namespace

const char *ota_running_version()
{
    return esp_app_get_description()->version;
}

void ota_mark_good()
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY) {
        esp_ota_mark_app_valid_cancel_rollback();
        ESP_LOGI(TAG, "%s started up fine: keeping it", ota_running_version());
    }
}

void ota_check()
{
    start(check_task, "ota_check");
}

void ota_install()
{
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_info.state != OtaState::Available) return;
    }
    start(install_task, "ota_install");
}

OtaInfo ota_info()
{
    std::lock_guard<std::mutex> lock(g_mu);
    return g_info;
}
