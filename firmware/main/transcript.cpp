#include "transcript.h"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <ctime>
#include <deque>
#include <mutex>

#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "settings.h"

static const char *TAG = "transcript";

namespace {

constexpr const char *kDir = BSP_SD_MOUNT_POINT "/kjv";
constexpr size_t kMaxQueued = 200;
constexpr int64_t kRemountEvery = 10;  // seconds between tries when the card is missing

enum class Kind { Start, Stop, Text, Verse };

struct Entry {
    time_t at;
    Kind kind;
    std::string a, b, c;  // text / label, why, verse text
};

std::mutex g_mu;
std::deque<Entry> g_queue;  // guarded by g_mu
std::atomic<bool> g_enabled{false};
std::atomic<bool> g_mounted{false};
std::mutex g_card_mu;  // mount/unmount and file access
TaskHandle_t g_task;
time_t g_last_mount_try = 0;

// Under g_card_mu.
bool ensure_mounted()
{
    if (g_mounted) return true;
    const time_t now = time(nullptr);
    if (g_last_mount_try && now - g_last_mount_try < kRemountEvery) return false;
    g_last_mount_try = now;
    const esp_err_t err = bsp_sdcard_mount();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "no microSD card (%s)", esp_err_to_name(err));
        return false;
    }
    mkdir(kDir, 0775);
    g_mounted = true;
    ESP_LOGI(TAG, "microSD mounted: %s, %llu MB", bsp_sdcard->cid.name,
             (unsigned long long)bsp_sdcard->csd.capacity * bsp_sdcard->csd.sector_size / (1024 * 1024));
    return true;
}

// Under g_card_mu. After a failed write: the card was probably pulled.
void drop_card()
{
    if (!g_mounted) return;
    bsp_sdcard_unmount();
    g_mounted = false;
    g_last_mount_try = time(nullptr);
    ESP_LOGW(TAG, "microSD write failed; will retry");
}

// Before internet time arrives the clock reads 1970.
bool dated(time_t at)
{
    tm t;
    localtime_r(&at, &t);
    return t.tm_year + 1900 >= 2025;
}

void file_name(time_t at, char *out, size_t n)
{
    if (!dated(at)) {
        snprintf(out, n, "%s/undated.txt", kDir);
        return;
    }
    tm t;
    localtime_r(&at, &t);
    snprintf(out, n, "%s/%04d-%02d-%02d.txt", kDir, t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
}

std::string stamp(time_t at)
{
    if (!dated(at)) return "--:--:--";
    tm t;
    localtime_r(&at, &t);
    char buf[12];
    strftime(buf, sizeof(buf), "%H:%M:%S", &t);
    return buf;
}

std::string format(const Entry &e)
{
    const std::string ts = stamp(e.at);
    switch (e.kind) {
    case Kind::Start: return "\n--- Listening " + ts + " ---\n";
    case Kind::Stop: return "--- Stopped " + ts + " ---\n";
    case Kind::Text: return ts + "  " + e.a + "\n";
    case Kind::Verse:
        return ts + "  \xE2\x86\x92 " + e.a + "  (" + e.b + ")\n          " + e.c + "\n";  // →
    }
    return {};
}

// Under g_card_mu.
bool write_entry(const Entry &e)
{
    char path[64];
    file_name(e.at, path, sizeof(path));
    struct stat st;
    const bool is_new = stat(path, &st) != 0;
    FILE *f = fopen(path, "a");
    if (!f) return false;
    if (is_new && dated(e.at)) {
        tm t;
        localtime_r(&e.at, &t);
        char head[64];
        strftime(head, sizeof(head), "KJV Cues transcript, %A %d %B %Y\n", &t);
        fputs(head, f);
    }
    const std::string line = format(e);
    const bool ok = fwrite(line.data(), 1, line.size(), f) == line.size();
    return fclose(f) == 0 && ok;
}

void writer_task(void *)
{
    while (true) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(kRemountEvery * 1000));
        while (true) {
            Entry e;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                if (g_queue.empty()) break;
                e = g_queue.front();
            }
            bool ok;
            {
                std::lock_guard<std::mutex> lock(g_card_mu);
                ok = ensure_mounted() && write_entry(e);
                if (!ok && g_mounted) drop_card();
            }
            if (!ok) break;  // keep it queued; try again later
            std::lock_guard<std::mutex> lock(g_mu);
            if (!g_queue.empty()) g_queue.pop_front();
        }
    }
}

void enqueue(Entry e)
{
    if (!g_enabled) return;
    e.at = time(nullptr);
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_queue.size() >= kMaxQueued) g_queue.pop_front();  // no card for a long while
        g_queue.push_back(std::move(e));
    }
    if (g_task) xTaskNotifyGive(g_task);
}

}  // namespace

void transcript_start()
{
    g_enabled = settings_transcripts();
    {
        std::lock_guard<std::mutex> lock(g_card_mu);
        ensure_mounted();  // also for downloads when saving is off
    }
    xTaskCreatePinnedToCore(writer_task, "transcript", 4096, nullptr, 3, &g_task, 0);
}

void transcript_set_enabled(bool on)
{
    settings_set_transcripts(on);
    if (on) {
        std::lock_guard<std::mutex> lock(g_card_mu);
        g_last_mount_try = 0;  // look for a card now
        ensure_mounted();
    }
    g_enabled = on;
}

bool transcript_enabled()
{
    return g_enabled;
}

bool transcript_card_present()
{
    return g_mounted;
}

void transcript_listening(bool on)
{
    enqueue(Entry{0, on ? Kind::Start : Kind::Stop, {}, {}, {}});
}

void transcript_text(const std::string &text)
{
    enqueue(Entry{0, Kind::Text, text, {}, {}});
}

void transcript_verse(const std::string &label, const std::string &why, const std::string &text)
{
    enqueue(Entry{0, Kind::Verse, label, why, text});
}

namespace {

// Under g_card_mu.
std::vector<TranscriptFile> list_files()
{
    std::vector<TranscriptFile> out;
    if (!ensure_mounted()) return out;
    DIR *d = opendir(kDir);
    if (!d) return out;
    while (dirent *ent = readdir(d)) {
        const std::string name = ent->d_name;
        if (name.size() < 5 || name.compare(name.size() - 4, 4, ".txt") != 0) continue;
        struct stat st;
        const std::string path = std::string(kDir) + "/" + name;
        out.push_back({name, stat(path.c_str(), &st) == 0 ? (uint32_t)st.st_size : 0});
    }
    closedir(d);
    // Dated names sort by date; "undated" sorts after the digits.
    std::sort(out.begin(), out.end(), [](const TranscriptFile &x, const TranscriptFile &y) {
        return x.name > y.name;
    });
    return out;
}

}  // namespace

std::vector<TranscriptFile> transcript_files()
{
    std::lock_guard<std::mutex> lock(g_card_mu);
    return list_files();
}

bool transcript_send(const std::string &name, TranscriptSink sink, void *ctx)
{
    std::lock_guard<std::mutex> lock(g_card_mu);
    // Only names the card actually lists, so no path tricks.
    bool found = false;
    for (const TranscriptFile &f : list_files()) found = found || f.name == name;
    if (!found) return false;
    FILE *f = fopen((std::string(kDir) + "/" + name).c_str(), "r");
    if (!f) return false;
    static char buf[2048];
    bool ok = true;
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof(buf), f)) > 0) ok = sink(buf, n, ctx);
    fclose(f);
    return ok;
}
