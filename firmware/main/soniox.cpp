#include "soniox.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_websocket_client.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "live.h"
#include "transcript.h"

static const char *TAG = "soniox";

namespace {

constexpr const char *kEndpoint = "wss://stt-rt.soniox.com/transcribe-websocket";
constexpr int kMaxSegmentWords = 30;
constexpr size_t kAudioBufferBytes = 16000 * 2 * 5;  // 5 s of 16 kHz s16 mono, in PSRAM
constexpr size_t kSendChunkBytes = 3200;             // 100 ms
constexpr int kSendTimeoutMs = 5000;

// Pause on silence.
constexpr int64_t kSilenceEndUs = 15 * 1000000LL;  // quiet this long ends the session
constexpr size_t kPreRollBytes = 16000 * 2;          // 1 s kept while waiting for voice
constexpr float kVoiceAboveFloorDb = 10.0f;          // a chunk this far above the floor is voice
constexpr float kVoiceMinDb = -55.0f;                // ...and at least this loud
constexpr int kWakeChunks = 3;                       // voiced chunks out of the last 5 to wake

StreamBufferHandle_t g_audio;
std::atomic<uint32_t> g_dropped_chunks{0};

const char *const kBookNames[] = {
    "Genesis", "Exodus", "Leviticus", "Numbers", "Deuteronomy", "Joshua", "Judges", "Ruth",
    "1 Samuel", "2 Samuel", "1 Kings", "2 Kings", "1 Chronicles", "2 Chronicles", "Ezra",
    "Nehemiah", "Esther", "Job", "Psalms", "Proverbs", "Ecclesiastes", "Song of Solomon",
    "Isaiah", "Jeremiah", "Lamentations", "Ezekiel", "Daniel", "Hosea", "Joel", "Amos",
    "Obadiah", "Jonah", "Micah", "Nahum", "Habakkuk", "Zephaniah", "Haggai", "Zechariah",
    "Malachi", "Matthew", "Mark", "Luke", "John", "Acts", "Romans", "1 Corinthians",
    "2 Corinthians", "Galatians", "Ephesians", "Philippians", "Colossians", "1 Thessalonians",
    "2 Thessalonians", "1 Timothy", "2 Timothy", "Titus", "Philemon", "Hebrews", "James",
    "1 Peter", "2 Peter", "1 John", "2 John", "3 John", "Jude", "Revelation",
};

esp_websocket_client_handle_t g_client;
std::string g_auth_header;
std::string g_config_json;
SegmentSink g_on_segment;
volatile bool g_ready = false;  // config sent on the current connection
volatile bool g_fatal = false;
volatile bool g_finished = false;  // server acknowledged end of stream
std::atomic<bool> g_want{false};   // user wants to listen (button)
std::atomic<bool> g_silence_pause{true};
std::atomic<int64_t> g_last_voice_us{0};  // last voiced chunk (or Listen press)
std::atomic<bool> g_wake{false};          // speech started: reconnect if idle
std::atomic<int64_t> g_last_rx_us{0};     // last message from Soniox
constexpr int64_t kStuckUs = 30 * 1000000LL;   // no reply this long: start over
constexpr int64_t kRetryUs = 5 * 1000000LL;    // after a failed start
float g_floor_db = -60.0f;                // noise floor estimate (mic task only)
std::atomic<int> g_floor_x10{-600};       // copy for the health log, dB x10
std::atomic<int> g_peak_x10{-900};        // loudest chunk since the last health line
std::atomic<int> g_voiced_chunks{0};      // voiced chunks since the last health line
uint8_t g_voiced_bits = 0;                // last 8 chunks, 1 = voiced (mic task only)

std::string g_rx;       // reassembly buffer for fragmented frames
std::string g_segment;  // committed, not yet handed on

std::string build_config(const std::string &api_key)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "api_key", api_key.c_str());
    cJSON_AddStringToObject(root, "model", "stt-rt-v5");
    cJSON_AddStringToObject(root, "audio_format", "pcm_s16le");
    cJSON_AddNumberToObject(root, "sample_rate", 16000);
    cJSON_AddNumberToObject(root, "num_channels", 1);
    const char *hints[] = {"en"};
    cJSON_AddItemToObject(root, "language_hints", cJSON_CreateStringArray(hints, 1));
    cJSON_AddBoolToObject(root, "enable_endpoint_detection", true);

    cJSON *context = cJSON_AddObjectToObject(root, "context");
    cJSON *general = cJSON_AddArrayToObject(context, "general");
    cJSON *topic = cJSON_CreateObject();
    cJSON_AddStringToObject(topic, "key", "topic");
    cJSON_AddStringToObject(topic, "value",
                            "Conversation that may quote or discuss the King James Bible");
    cJSON_AddItemToArray(general, topic);
    cJSON_AddItemToObject(context, "terms",
                          cJSON_CreateStringArray(kBookNames, sizeof(kBookNames) / sizeof(*kBookNames)));

    char *s = cJSON_PrintUnformatted(root);
    std::string out(s);
    cJSON_free(s);
    cJSON_Delete(root);
    return out;
}

bool is_control(const char *t)
{
    // "<end>" (endpoint) and "<fin>" (finalize), possibly padded.
    while (*t == ' ') t++;
    if (*t != '<') return false;
    const char *p = t + 1;
    while (*p >= 'a' && *p <= 'z') p++;
    if (p == t + 1 || *p != '>') return false;
    p++;
    while (*p == ' ') p++;
    return *p == '\0';
}

int count_words(const std::string &s)
{
    int n = 0;
    bool in = false;
    for (char c : s) {
        const bool sp = isspace((unsigned char)c);
        if (!sp && !in) n++;
        in = !sp;
    }
    return n;
}

std::string collapse_ws(const std::string &s)
{
    std::string out;
    bool space = false;
    for (char c : s) {
        if (isspace((unsigned char)c)) {
            space = !out.empty();
        } else {
            if (space) out += ' ';
            out += c;
            space = false;
        }
    }
    return out;
}

void flush_segment()
{
    const std::string text = collapse_ws(g_segment);
    g_segment.clear();
    if (text.empty()) return;
    ESP_LOGI(TAG, "segment: %s", text.c_str());
    if (g_on_segment) g_on_segment(text);
}

bool ends_sentence(const std::string &s)
{
    size_t i = s.find_last_not_of(" \t\r\n");
    if (i == std::string::npos) return false;
    if (strchr("\"')]", s[i]) && i > 0) i--;
    return s[i] == '.' || s[i] == '?' || s[i] == '!';
}

void handle_message(const char *data, size_t len)
{
    cJSON *msg = cJSON_ParseWithLength(data, len);
    if (!msg) {
        ESP_LOGW(TAG, "unparseable message (%u bytes)", (unsigned)len);
        return;
    }
    const cJSON *code = cJSON_GetObjectItem(msg, "error_code");
    if (cJSON_IsNumber(code) && code->valueint) {
        const cJSON *m = cJSON_GetObjectItem(msg, "error_message");
        const int c = code->valueint;
        char detail[96];
        snprintf(detail, sizeof(detail), "Soniox error %d: %.70s", c,
                 cJSON_IsString(m) ? m->valuestring : "unknown");
        ESP_LOGE(TAG, "%s", detail);
        // Errors a retry won't fix: bad/expired key, no credit, forbidden.
        if (c == 400 || c == 401 || c == 402 || c == 403) {
            g_fatal = true;
        }
        live_set_stt(SttState::Error, detail);
        cJSON_Delete(msg);
        return;
    }

    std::string interim;
    bool endpoint = false;
    std::string new_final;
    const cJSON *tokens = cJSON_GetObjectItem(msg, "tokens");
    const cJSON *tok;
    cJSON_ArrayForEach(tok, tokens)
    {
        const cJSON *text = cJSON_GetObjectItem(tok, "text");
        if (!cJSON_IsString(text)) continue;
        const bool is_final = cJSON_IsTrue(cJSON_GetObjectItem(tok, "is_final"));
        if (is_control(text->valuestring)) {
            if (is_final) endpoint = true;
            continue;
        }
        if (is_final) {
            new_final += text->valuestring;
        } else {
            interim += text->valuestring;
        }
    }
    const bool finished = cJSON_IsTrue(cJSON_GetObjectItem(msg, "finished"));
    cJSON_Delete(msg);
    if (finished) g_finished = true;

    g_segment += new_final;
    live_append_final(new_final);
    live_set_interim(collapse_ws(interim));

    const bool interim_empty = collapse_ws(interim).empty();
    if (endpoint || (ends_sentence(g_segment) && interim_empty) ||
        count_words(g_segment) >= kMaxSegmentWords || finished) {
        flush_segment();
    }
}

void on_ws_event(void *, esp_event_base_t, int32_t id, void *event_data)
{
    auto *ev = static_cast<esp_websocket_event_data_t *>(event_data);
    switch (id) {
    case WEBSOCKET_EVENT_CONNECTED: {
        if (!g_want) break;  // paused meanwhile; the sender task stops us
        ESP_LOGI(TAG, "connected; sending config");
        const int sent = esp_websocket_client_send_text(g_client, g_config_json.data(),
                                                        g_config_json.size(), pdMS_TO_TICKS(5000));
        if (sent == (int)g_config_json.size()) {
            g_ready = true;
            live_set_stt(SttState::Listening, "Listening");
        } else {
            ESP_LOGE(TAG, "config send failed (%d)", sent);
        }
        break;
    }
    case WEBSOCKET_EVENT_DISCONNECTED:
    case WEBSOCKET_EVENT_CLOSED:
        g_ready = false;
        flush_segment();  // don't lose words committed right before the drop
        live_set_interim("");
        if (g_want && !g_fatal) {
            ESP_LOGW(TAG, "disconnected; will reconnect");
            live_set_stt(SttState::Reconnecting, "Soniox reconnecting");
        }
        break;
    case WEBSOCKET_EVENT_DATA:
        g_last_rx_us = esp_timer_get_time();
        if (ev->op_code != 0x1 && ev->op_code != 0x0) break;  // text / continuation
        if (ev->payload_offset == 0) g_rx.clear();
        g_rx.append(ev->data_ptr, ev->data_len);
        if (ev->payload_offset + ev->data_len >= ev->payload_len) {
            handle_message(g_rx.data(), g_rx.size());
            g_rx.clear();
        }
        break;
    case WEBSOCKET_EVENT_ERROR:
        ESP_LOGE(TAG, "error: type %d, handshake status %d, tls err 0x%x, errno %d",
                 ev->error_handle.error_type, ev->error_handle.esp_ws_handshake_status_code,
                 ev->error_handle.esp_tls_last_esp_err, ev->error_handle.esp_transport_sock_errno);
        if (ev->error_handle.esp_ws_handshake_status_code == 401 ||
            ev->error_handle.esp_ws_handshake_status_code == 403) {
            g_fatal = true;
            live_set_stt(SttState::Error, "Soniox rejected the API key");
        }
        break;
    default:
        break;
    }
}

// Graceful stop: send what's buffered, end the stream so Soniox finalizes the
// last words, wait briefly for them, then disconnect. Nothing is billed while
// stopped.
void end_session(uint8_t *chunk, bool idle)
{
    if (g_ready && esp_websocket_client_is_connected(g_client)) {
        size_t n;
        while ((n = xStreamBufferReceive(g_audio, chunk, kSendChunkBytes, 0)) > 0) {
            if (esp_websocket_client_send_bin(g_client, reinterpret_cast<const char *>(chunk), n,
                                              pdMS_TO_TICKS(kSendTimeoutMs)) < 0) {
                break;
            }
        }
        // An empty text frame ends the stream; Soniox replies with the final
        // tokens and "finished".
        g_finished = false;
        esp_websocket_client_send_text(g_client, "", 0, pdMS_TO_TICKS(2000));
        for (int i = 0; i < 30 && !g_finished; i++) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
    g_ready = false;
    esp_websocket_client_stop(g_client);
    // When idle, audio keeps arriving as pre-roll for the next session.
    if (!idle) xStreamBufferReset(g_audio);
    flush_segment();
    live_set_interim("");
    live_set_stt(SttState::Off, idle ? "Waiting for speech" : "Paused");
    ESP_LOGI(TAG, "%s%s", idle ? "quiet: session ended, waiting for speech" : "listening stopped",
             g_finished ? "" : " (no final ack)");
}

// Wanted while the user is listening and, with pause on silence, someone
// has spoken recently.
bool session_wanted(int64_t now)
{
    if (!g_want) return false;
    if (!g_silence_pause) return true;
    return now - g_last_voice_us.load() < kSilenceEndUs;
}

// Voice activity from loudness against a tracked noise floor. The floor
// follows quiet stretches down quickly and creeps up slowly, so a steady
// background (fan, hum) becomes the floor but speech doesn't. Waking needs a
// few voiced chunks close together, so a single knock doesn't reconnect;
// any voiced chunk keeps an open session going.
void detect_voice(const int16_t *samples, size_t count)
{
    double sum = 0;
    for (size_t i = 0; i < count; i++) sum += (double)samples[i] * samples[i];
    const float rms = sqrtf(sum / count);
    const float db = rms > 0.5f ? 20.0f * log10f(rms / 32768.0f) : -90.0f;

    if (db < g_floor_db) {
        g_floor_db += (db - g_floor_db) * 0.3f;
    } else {
        g_floor_db += 0.01f;  // 6 dB a minute
    }
    g_floor_db = fminf(fmaxf(g_floor_db, -80.0f), -35.0f);

    const bool voiced = db > g_floor_db + kVoiceAboveFloorDb && db > kVoiceMinDb;
    g_floor_x10 = (int)(g_floor_db * 10);
    if ((int)(db * 10) > g_peak_x10) g_peak_x10 = (int)(db * 10);
    if (voiced) g_voiced_chunks++;
    g_voiced_bits = (uint8_t)((g_voiced_bits << 1) | (voiced ? 1 : 0));
    if (!voiced) return;
    const int recent = __builtin_popcount(g_voiced_bits & 0x1F);
    const int64_t now = esp_timer_get_time();
    if (now - g_last_voice_us.load() < kSilenceEndUs) {
        g_last_voice_us = now;  // session open: any voice keeps it going
    } else if (recent >= kWakeChunks) {
        g_last_voice_us = now;
        if (!g_wake.exchange(true)) {
            ESP_LOGI(TAG, "voice: %.1f dBFS, floor %.1f dBFS", db, g_floor_db);
        }
    }
}

// Drains the audio buffer onto the socket. A weak Wi-Fi link can stall a
// write for a second or more; doing that here (not in the mic task) with a
// generous timeout keeps the stream alive. Audio captured while reconnecting
// is sent once the new session is configured; if the outage outlasts the
// buffer, the oldest audio is discarded.
void sender_task(void *)
{
    static uint8_t chunk[kSendChunkBytes];
    bool running = false;  // client started
    bool idle = false;     // listening, but session ended for quiet
    bool resume = false;   // next session continues this one: keep the buffer
    int64_t session_start = 0;
    int64_t retry_at = 0;
    int64_t health_at = 0;
    unsigned sessions = 0, start_failures = 0, restarts = 0;
    size_t sent_bytes = 0;
    int64_t window_start = esp_timer_get_time();
    while (true) {
        const int64_t now = esp_timer_get_time();
        if (running && now - window_start >= 5000000) {
            // One line of link health every 5 s.
            wifi_ap_record_t ap = {};
            const int rssi = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
            const size_t queued = g_audio ? xStreamBufferBytesAvailable(g_audio) : 0;
            ESP_LOGI(TAG, "link: sent %.1f KB/s (need 31.3), queued %.1fs, dropped %u, rssi %d, "
                     "internal free %u KB (largest %u KB)",
                     sent_bytes / 1024.0 / ((now - window_start) / 1e6), queued / 32000.0,
                     (unsigned)g_dropped_chunks.load(), rssi,
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                     (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
            sent_bytes = 0;
            window_start = now;
        }
        if (now >= health_at) {
            // Every 30 s, listening or not: to spot leaks over long sessions.
            health_at = now + 30 * 1000000LL;
            ESP_LOGI(TAG, "health: internal free %u KB (largest %u KB, lowest %u KB), psram free %u KB, "
                     "sessions %u, start failures %u, restarts %u, sender stack left %u",
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                     (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
                     (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), sessions, start_failures,
                     restarts, (unsigned)uxTaskGetStackHighWaterMark(nullptr));
            ESP_LOGI(TAG, "voice: %s, floor %.1f dB, 30s peak %.1f dB, voiced %d/300 chunks, last voice %llds ago",
                     !g_want ? "paused" : running ? "session open" : "waiting for speech", g_floor_x10 / 10.0,
                     g_peak_x10.exchange(-900) / 10.0, g_voiced_chunks.exchange(0),
                     (long long)((now - g_last_voice_us.load()) / 1000000));
        }
        // A session that hasn't heard from Soniox in a while is stuck
        // (reconnects failing, or a stream that stopped answering): start over.
        const bool quiet_reply = now - std::max(session_start, g_last_rx_us.load()) > kStuckUs;
        const bool talking = now - g_last_voice_us.load() < 10 * 1000000LL;
        if (running && g_want && quiet_reply && (!g_ready || talking)) {
            restarts++;
            ESP_LOGW(TAG, "no reply from Soniox for %lld s (%s): starting a new session",
                     (long long)(kStuckUs / 1000000), g_ready ? "connected" : "not connected");
            g_ready = false;
            esp_websocket_client_stop(g_client);
            flush_segment();
            live_set_interim("");
            running = false;
            resume = true;
        }
        // Start/stop the session here: the client can't be stopped from its
        // own event handler, and stopping blocks, so not from the UI either.
        if (g_fatal && running) {
            esp_websocket_client_stop(g_client);
            running = false;
            g_ready = false;
            g_want = false;
            live_set_listening(false);
            ESP_LOGE(TAG, "stopped after a fatal error");
        }
        const bool wanted = session_wanted(now);
        if (wanted && !running && now >= retry_at) {
            g_fatal = false;
            g_finished = false;
            // Coming back from quiet, the buffer holds the pre-roll: keep it.
            if (!idle && !resume) xStreamBufferReset(g_audio);
            live_set_stt(SttState::Connecting, idle ? "Voice: reconnecting" : "Connecting to Soniox");
            const esp_err_t err = esp_websocket_client_start(g_client);
            if (err != ESP_OK) {
                // Seen as transcription silently stopping. Usually memory:
                // the client needs a fresh task each time.
                start_failures++;
                ESP_LOGE(TAG, "couldn't start the connection (%s); internal free %u KB, largest %u KB",
                         esp_err_to_name(err), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                         (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
                live_set_stt(SttState::Reconnecting, "Couldn't connect: retrying");
                esp_websocket_client_stop(g_client);  // in case it half started
                retry_at = now + kRetryUs;
                resume = true;
                continue;
            }
            sessions++;
            ESP_LOGI(TAG, "%s (session %u)", idle ? "voice: starting a session" : resume ? "session restarted" : "listening started",
                     sessions);
            idle = false;
            resume = false;
            g_wake = false;
            running = true;
            session_start = esp_timer_get_time();
            window_start = session_start;
            sent_bytes = 0;
        }
        if (!g_want) resume = false;
        if (!wanted && running) {
            idle = g_want;
            end_session(chunk, idle);
            running = false;
            continue;
        }
        if (idle && !g_want) {
            // Stop pressed while waiting for speech.
            idle = false;
            xStreamBufferReset(g_audio);
            live_set_stt(SttState::Off, "Paused");
            ESP_LOGI(TAG, "listening stopped");
        }
        if (idle) {
            // Keep only the newest second, ready to send when voice returns.
            while (xStreamBufferBytesAvailable(g_audio) > kPreRollBytes) {
                xStreamBufferReceive(g_audio, chunk, kSendChunkBytes, 0);
            }
        }
        if (!running) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (!g_ready || !esp_websocket_client_is_connected(g_client)) {
            // Keep the most recent audio: discard from the front when nearly full.
            while (xStreamBufferBytesAvailable(g_audio) > kAudioBufferBytes - 2 * kSendChunkBytes) {
                xStreamBufferReceive(g_audio, chunk, kSendChunkBytes, 0);
            }
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        const size_t n = xStreamBufferReceive(g_audio, chunk, kSendChunkBytes, pdMS_TO_TICKS(200));
        if (n == 0) continue;
        const int sent = esp_websocket_client_send_bin(g_client, reinterpret_cast<const char *>(chunk),
                                                       n, pdMS_TO_TICKS(kSendTimeoutMs));
        if (sent < 0) {
            ESP_LOGW(TAG, "audio send failed after %d ms", kSendTimeoutMs);
        } else {
            sent_bytes += sent;
        }
    }
}

}  // namespace

void soniox_start(const std::string &api_key, SegmentSink on_segment)
{
    g_on_segment = on_segment;
    g_config_json = build_config(api_key);
    g_auth_header = "Authorization: Bearer " + api_key + "\r\n";

    esp_websocket_client_config_t cfg = {};
    cfg.uri = kEndpoint;
    cfg.headers = g_auth_header.c_str();
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.buffer_size = 4096;
    cfg.task_stack = 8192;
    cfg.reconnect_timeout_ms = 3000;
    cfg.network_timeout_ms = 10000;
    cfg.enable_close_reconnect = true;  // sessions end normally; start a new one

    g_client = esp_websocket_client_init(&cfg);
    esp_websocket_register_events(g_client, WEBSOCKET_EVENT_ANY, on_ws_event, nullptr);
    g_audio = xStreamBufferCreateWithCaps(kAudioBufferBytes, 1, MALLOC_CAP_SPIRAM);
    if (!g_want) {
        live_set_stt(SttState::Off, "Paused");
    }
    // The sender task connects when listening is switched on.
    xTaskCreatePinnedToCore(sender_task, "stt_send", 6144, nullptr, 5, nullptr, 1);
}

void soniox_set_listening(bool on)
{
    // Pressing Listen counts as voice, so a session starts right away.
    if (on) g_last_voice_us = esp_timer_get_time();
    if (on != g_want) transcript_listening(on);
    g_want = on;
    live_set_listening(on);
    if (on && !g_client) {
        live_set_stt(SttState::Connecting, "Waiting for Wi-Fi");
    }
}

bool soniox_is_listening()
{
    return g_want;
}

void soniox_set_silence_pause(bool on)
{
    // Turning it off mid-silence reconnects at once.
    g_last_voice_us = esp_timer_get_time();
    g_silence_pause = on;
}

bool soniox_silence_pause()
{
    return g_silence_pause;
}

void soniox_send_pcm(const int16_t *samples, size_t count)
{
    // Called from the mic task: never block on the network here.
    if (!g_audio || !g_want) return;
    detect_voice(samples, count);
    const size_t bytes = count * sizeof(int16_t);
    if (xStreamBufferSpacesAvailable(g_audio) < bytes) {
        g_dropped_chunks++;
        return;
    }
    xStreamBufferSend(g_audio, samples, bytes, 0);
}
