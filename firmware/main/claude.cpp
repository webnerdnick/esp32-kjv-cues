#include "claude.h"

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"

static const char *TAG = "claude";

namespace {

constexpr const char *kUrl = "https://api.anthropic.com/v1/messages";
constexpr const char *kModel = "claude-haiku-5-5";
constexpr size_t kMaxResponse = 32 * 1024;

const char kSystem[] =
    "You listen in on a live, spoken conversation through a small device on the table and suggest King James "
    "Bible passages that speak to what is being discussed right now. The user glances at your suggestion "
    "mid-conversation, so relevance to the latest few sentences matters more than anything said earlier.\n\n"
    "The transcript comes from speech recognition: expect missing punctuation, misheard words, and no speaker "
    "labels.\n\n"
    "Suggest at most 2 passages, best first. Prefer passages that address the situation, feeling or question "
    "directly over ones that merely share a word. Well-known verses are good when they fit; a lesser-known "
    "verse that fits better is better. If someone quotes or paraphrases scripture, identify that passage. Do "
    "not repeat anything in the \"already shown\" list. If the latest talk is small talk or logistics with no "
    "meaningful connection, return an empty list - an empty list is better than a forced match.\n\n"
    "Use KJV versification and standard English book names.";

// JSON schema for structured output (output_config.format).
const char kSchema[] = R"({
  "type": "object",
  "properties": {
    "suggestions": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "reference": {"type": "string", "description": "KJV reference like \"Philippians 4:6-7\" or \"John 3:16\". Ranges stay within one chapter, at most 4 verses."},
          "reason": {"type": "string", "description": "Why it fits, in at most 8 words."}
        },
        "required": ["reference", "reason"],
        "additionalProperties": false
      }
    }
  },
  "required": ["suggestions"],
  "additionalProperties": false
})";

std::string build_body(const kjv::ClaudeAsk &ask)
{
    std::string shown;
    for (size_t i = 0; i < ask.shown.size(); i++) shown += (i ? "; " : "") + ask.shown[i];
    if (shown.empty()) shown = "none";
    const std::string user = "Already shown: " + shown + "\n\n<transcript>\n" + ask.transcript +
                             "\n</transcript>\n\nThe end of the transcript is the most recent speech.";

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "model", kModel);
    // Thinking is on by default on Haiku 5.5 and counts toward max_tokens.
    cJSON_AddNumberToObject(root, "max_tokens", 4000);
    cJSON *oc = cJSON_AddObjectToObject(root, "output_config");
    cJSON_AddStringToObject(oc, "effort", "low");
    cJSON *format = cJSON_AddObjectToObject(oc, "format");
    cJSON_AddStringToObject(format, "type", "json_schema");
    cJSON_AddItemToObject(format, "schema", cJSON_Parse(kSchema));
    cJSON_AddStringToObject(root, "system", kSystem);
    cJSON *messages = cJSON_AddArrayToObject(root, "messages");
    cJSON *msg = cJSON_CreateObject();
    cJSON_AddStringToObject(msg, "role", "user");
    cJSON_AddStringToObject(msg, "content", user.c_str());
    cJSON_AddItemToArray(messages, msg);

    char *text = cJSON_PrintUnformatted(root);
    std::string body = text ? text : "";
    cJSON_free(text);
    cJSON_Delete(root);
    return body;
}

esp_err_t on_http_event(esp_http_client_event_t *ev)
{
    auto *body = static_cast<std::string *>(ev->user_data);
    if (ev->event_id == HTTP_EVENT_ON_DATA && body->size() + ev->data_len <= kMaxResponse) {
        body->append(static_cast<const char *>(ev->data), ev->data_len);
    }
    return ESP_OK;
}

// Reads {"suggestions":[{"reference","reason"}]} out of the response's text block.
bool parse_response(const std::string &body, std::vector<kjv::ClaudePick> *picks)
{
    cJSON *root = cJSON_Parse(body.c_str());
    if (!root) return false;
    bool ok = true;
    const cJSON *stop = cJSON_GetObjectItem(root, "stop_reason");
    if (cJSON_IsString(stop) && strcmp(stop->valuestring, "refusal") == 0) {
        ESP_LOGW(TAG, "request declined (refusal)");
    } else {
        const cJSON *content = cJSON_GetObjectItem(root, "content");
        const cJSON *block;
        ok = false;
        cJSON_ArrayForEach(block, content)
        {
            const cJSON *type = cJSON_GetObjectItem(block, "type");
            const cJSON *text = cJSON_GetObjectItem(block, "text");
            if (!cJSON_IsString(type) || strcmp(type->valuestring, "text") != 0 || !cJSON_IsString(text)) continue;
            cJSON *out = cJSON_Parse(text->valuestring);
            const cJSON *items = cJSON_GetObjectItem(out, "suggestions");
            const cJSON *item;
            cJSON_ArrayForEach(item, items)
            {
                const cJSON *ref = cJSON_GetObjectItem(item, "reference");
                const cJSON *why = cJSON_GetObjectItem(item, "reason");
                if (cJSON_IsString(ref) && cJSON_IsString(why)) picks->push_back({ref->valuestring, why->valuestring});
            }
            ok = out != nullptr;
            cJSON_Delete(out);
            break;
        }
        if (!ok && cJSON_IsString(stop)) ESP_LOGW(TAG, "no usable output (stop_reason %s)", stop->valuestring);
    }
    cJSON_Delete(root);
    return ok;
}

}  // namespace

ClaudeResult claude_suggest(const std::string &api_key, const kjv::ClaudeAsk &ask,
                            std::vector<kjv::ClaudePick> *picks)
{
    picks->clear();
    const std::string body = build_body(ask);
    std::string response;
    esp_http_client_config_t cfg = {};
    cfg.url = kUrl;
    cfg.method = HTTP_METHOD_POST;
    cfg.timeout_ms = 30000;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.event_handler = on_http_event;
    cfg.user_data = &response;
    cfg.buffer_size_tx = 2048;
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return ClaudeResult::Failed;
    esp_http_client_set_header(client, "content-type", "application/json");
    esp_http_client_set_header(client, "x-api-key", api_key.c_str());
    esp_http_client_set_header(client, "anthropic-version", "2026-10-21");
    esp_http_client_set_post_field(client, body.data(), body.size());

    const esp_err_t err = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "request failed: %s", esp_err_to_name(err));
        return ClaudeResult::Failed;
    }
    if (status == 401 || status == 403) {
        ESP_LOGW(TAG, "HTTP %d: API key rejected", status);
        return ClaudeResult::KeyRejected;
    }
    if (status != 200) {
        // 429 rate limit, 529 overloaded, 5xx: the engine falls back to
        // offline suggestions for a couple of minutes, then tries again.
        ESP_LOGW(TAG, "HTTP %d: %.200s", status, response.c_str());
        return ClaudeResult::Failed;
    }
    if (!parse_response(response, picks)) {
        ESP_LOGW(TAG, "unreadable response");
        return ClaudeResult::Failed;
    }
    return ClaudeResult::Ok;
}
