#include "portal.h"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "wifi.h"

static const char *TAG = "portal";

namespace {

std::mutex g_mu;
PortalInfo g_info;    // guarded by g_mu
Settings g_current;   // guarded by g_mu
std::vector<ApInfo> g_scan;  // guarded by g_mu
int g_bad_pins = 0;
httpd_handle_t g_server;
TaskHandle_t g_dns_task;
volatile bool g_dns_run;

// ---- helpers -------------------------------------------------------------------

std::string random_string(const char *alphabet, int n)
{
    const size_t k = strlen(alphabet);
    std::string s;
    for (int i = 0; i < n; i++) s += alphabet[esp_random() % k];
    return s;
}

std::string json_escape(const std::string &in)
{
    std::string out;
    for (unsigned char c : in) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += (char)c;
        } else if (c < 0x20) {
            char buf[8];
            snprintf(buf, sizeof(buf), "\\u%04x", c);
            out += buf;
        } else {
            out += (char)c;
        }
    }
    return out;
}

std::string url_decode(const std::string &in)
{
    std::string out;
    for (size_t i = 0; i < in.size(); i++) {
        if (in[i] == '+') {
            out += ' ';
        } else if (in[i] == '%' && i + 2 < in.size()) {
            out += (char)strtol(in.substr(i + 1, 2).c_str(), nullptr, 16);
            i += 2;
        } else {
            out += in[i];
        }
    }
    return out;
}

std::string form_field(const std::string &body, const char *name)
{
    const std::string key = std::string(name) + "=";
    size_t pos = 0;
    while (pos < body.size()) {
        const size_t end = std::min(body.find('&', pos), body.size());
        if (body.compare(pos, key.size(), key) == 0) return url_decode(body.substr(pos + key.size(), end - pos - key.size()));
        pos = end + 1;
    }
    return {};
}

std::string trim(const std::string &s)
{
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

esp_err_t send_json(httpd_req_t *req, const std::string &json, const char *status = "200 OK")
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, json.data(), json.size());
}

void set_state(PortalState state, const std::string &message)
{
    std::lock_guard<std::mutex> lock(g_mu);
    g_info.state = state;
    g_info.message = message;
}

// ---- the page --------------------------------------------------------------------

const char kPage[] = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>KJV Cues setup</title>
<style>
body{font-family:system-ui,sans-serif;background:#111;color:#eee;margin:0;padding:20px;max-width:480px}
h1{font-size:22px;color:#f0c860;margin:0 0 4px}p.sub{color:#999;margin:0 0 20px}
label{display:block;margin:16px 0 6px;color:#bbb;font-size:14px}
select,input,textarea{width:100%;box-sizing:border-box;padding:12px;font-size:16px;border-radius:8px;border:1px solid #444;background:#1c1c1c;color:#eee}
textarea{height:90px;font-family:monospace;font-size:13px;word-break:break-all}
.row{display:flex;gap:8px}.row>*{flex:1}.small{font-size:13px;color:#888;margin-top:6px}
button{margin-top:24px;width:100%;padding:14px;font-size:17px;border:0;border-radius:8px;background:#2e7d32;color:#fff}
button:disabled{background:#444}
#msg{margin-top:16px;padding:12px;border-radius:8px;display:none}
.ok{background:#1b3d1f;color:#9f9}.err{background:#3d1b1b;color:#f99}.busy{background:#333;color:#ccc}
</style></head><body>
<h1>KJV Cues</h1><p class="sub" id="sub">Wi-Fi and transcription settings</p>
<form id="f">
<div id="pinbox" style="display:none"><label>PIN shown on the device</label>
<input name="pin" inputmode="numeric" autocomplete="off" maxlength="6"></div>
<label>Wi-Fi network (2.4 GHz)</label>
<div class="row"><select id="nets"></select></div>
<input id="ssid" name="ssid" placeholder="Network name" style="margin-top:8px;display:none" autocomplete="off">
<label>Wi-Fi password</label>
<input id="pw" name="password" type="password" autocomplete="off">
<div class="small"><label style="display:inline;margin:0"><input type="checkbox" id="show" style="width:auto"> show</label>
<span id="pwhint"></span></div>
<label>Soniox API key</label>
<textarea id="key" name="key" autocomplete="off" autocapitalize="off" spellcheck="false"></textarea>
<div class="small" id="keyhint"></div>
<label>Anthropic API key <span style="color:#777">(optional)</span></label>
<textarea id="akey" name="akey" autocomplete="off" autocapitalize="off" spellcheck="false" style="height:70px"></textarea>
<div class="small" id="akeyhint"></div>
<div class="small" id="akeyrm" style="display:none"><label style="display:inline;margin:0"><input type="checkbox" name="akey_remove" value="1" style="width:auto"> remove the saved Anthropic key</label></div>
<button id="save">Save</button>
</form>
<div id="msg"></div>
<script>
const $=id=>document.getElementById(id);let info={};
function msg(t,c){const m=$('msg');m.textContent=t;m.className=c;m.style.display=t?'block':'none'}
function pick(){const v=$('nets').value;$('ssid').style.display=v==='__other__'?'block':'none';if(v!=='__other__')$('ssid').value=v;
 $('pwhint').textContent=(v===info.ssid&&info.has_password)?' Leave blank to keep the saved password.':''}
async function load(){
 info=await (await fetch('/info')).json();
 $('pinbox').style.display=info.need_pin?'block':'none';
 $('keyhint').textContent=info.key_hint?('Saved key: '+info.key_hint+'. Leave blank to keep it.'):'Paste the key from console.soniox.com.';
 $('akeyhint').textContent=info.akey_hint?('Saved key: '+info.akey_hint+'. Leave blank to keep it.'):'For Claude suggestions (Haiku). From console.anthropic.com. Leave blank for offline suggestions only.';
 $('akeyrm').style.display=info.akey_hint?'block':'none';
 const nets=await (await fetch('/scan')).json();const s=$('nets');s.innerHTML='';
 const names=nets.map(n=>n.ssid);if(info.ssid&&!names.includes(info.ssid))nets.unshift({ssid:info.ssid,rssi:null});
 for(const n of nets){const o=document.createElement('option');o.value=n.ssid;
  o.textContent=n.ssid+(n.rssi==null?'':n.rssi>-60?'  ▂▄▆█':n.rssi>-70?'  ▂▄▆':n.rssi>-80?'  ▂▄':'  ▂')+(n.open?'  (open)':'');s.appendChild(o)}
 const o=document.createElement('option');o.value='__other__';o.textContent='Other…';s.appendChild(o);
 if(info.ssid)s.value=info.ssid;pick()}
$('nets').onchange=pick;$('show').onchange=()=>$('pw').type=$('show').checked?'text':'password';
async function poll(){for(;;){await new Promise(r=>setTimeout(r,1000));
 let st;try{st=await (await fetch('/status')).json()}catch(e){msg('Waiting for the device… (if this page stops responding, rejoin the KJV-Cues network or check the device screen)','busy');continue}
 if(st.state==='testing'){msg(st.message||'Connecting…','busy');continue}
 if(st.state==='done'){msg(st.message,'ok');return}
 msg(st.message,'err');$('save').disabled=false;return}}
$('f').onsubmit=async e=>{e.preventDefault();$('save').disabled=true;msg('Saving…','busy');
 const body=new URLSearchParams(new FormData($('f')));
 try{const r=await fetch('/save',{method:'POST',body});const j=await r.json();
  if(!r.ok){msg(j.message,'err');$('save').disabled=false;return}poll()}
 catch(e){poll()}};
load().catch(e=>msg('Could not reach the device: '+e,'err'));
</script></body></html>)HTML";

// ---- handlers ----------------------------------------------------------------------

esp_err_t page_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, kPage, sizeof(kPage) - 1);
}

esp_err_t info_get(httpd_req_t *req)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const bool has_key = !g_current.soniox_key.empty();
    std::string j = "{\"ssid\":\"" + json_escape(g_current.wifi_ssid) + "\",\"has_password\":" +
                    (g_current.wifi_password.empty() ? "false" : "true") + ",\"key_hint\":\"" +
                    (has_key ? json_escape(settings_key_hint(g_current.soniox_key)) : "") + "\",\"akey_hint\":\"" +
                    (g_current.anthropic_key.empty() ? "" : json_escape(settings_key_hint(g_current.anthropic_key))) +
                    "\",\"need_pin\":" +
                    (g_info.mode == PortalMode::Lan ? "true" : "false") + "}";
    return send_json(req, j);
}

esp_err_t scan_get(httpd_req_t *req)
{
    std::vector<ApInfo> nets;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        nets = g_scan;
    }
    if (nets.empty()) {
        nets = wifi_scan();
        std::lock_guard<std::mutex> lock(g_mu);
        g_scan = nets;
    }
    std::string j = "[";
    for (size_t i = 0; i < nets.size() && i < 20; i++) {
        if (i) j += ",";
        j += "{\"ssid\":\"" + json_escape(nets[i].ssid) + "\",\"rssi\":" + std::to_string(nets[i].rssi) +
             ",\"open\":" + (nets[i].open ? "true" : "false") + "}";
    }
    return send_json(req, j + "]");
}

esp_err_t status_get(httpd_req_t *req)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const char *st = g_info.state == PortalState::Testing ? "testing"
                     : g_info.state == PortalState::Done  ? "done"
                     : g_info.state == PortalState::Failed ? "failed"
                                                            : "idle";
    return send_json(req, std::string("{\"state\":\"") + st + "\",\"message\":\"" + json_escape(g_info.message) + "\"}");
}

void restart_soon(void *)
{
    vTaskDelay(pdMS_TO_TICKS(3000));
    esp_restart();
}

// Setup mode: prove the Wi-Fi works before saving.
void apply_task(void *arg)
{
    auto *s = static_cast<Settings *>(arg);
    set_state(PortalState::Testing, "Connecting to " + s->wifi_ssid + "…");
    const std::string err = wifi_try_connect(s->wifi_ssid, s->wifi_password, 15000);
    if (!err.empty()) {
        ESP_LOGW(TAG, "test connect failed: %s", err.c_str());
        set_state(PortalState::Failed, err + ". Check the network and password and try again.");
    } else if (!settings_save(*s)) {
        set_state(PortalState::Failed, "Couldn't save the settings.");
    } else {
        set_state(PortalState::Done, "Connected and saved. The device is restarting.");
        restart_soon(nullptr);
    }
    delete s;
    vTaskDelete(nullptr);
}

esp_err_t save_post(httpd_req_t *req)
{
    if (req->content_len > 2048) return send_json(req, "{\"message\":\"Too long\"}", "400 Bad Request");
    std::string body(req->content_len, '\0');
    size_t got = 0;
    while (got < body.size()) {
        const int r = httpd_req_recv(req, body.data() + got, body.size() - got);
        if (r <= 0) return ESP_FAIL;
        got += r;
    }

    Settings next;
    PortalMode mode;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        mode = g_info.mode;
        if (g_info.state == PortalState::Testing) {
            return send_json(req, "{\"message\":\"Still busy, one moment\"}", "409 Conflict");
        }
        if (mode == PortalMode::Lan) {
            if (form_field(body, "pin") != g_info.pin) {
                if (++g_bad_pins >= 5) {
                    g_info.pin = random_string("0123456789", 6);  // stop guessing
                    g_bad_pins = 0;
                }
                return send_json(req, "{\"message\":\"Wrong PIN. Use the one on the device screen.\"}",
                                 "403 Forbidden");
            }
        }
        next.wifi_ssid = trim(form_field(body, "ssid"));
        next.wifi_password = form_field(body, "password");
        next.soniox_key = trim(form_field(body, "key"));
        // Blank means keep what's saved.
        if (next.wifi_password.empty() && next.wifi_ssid == g_current.wifi_ssid) {
            next.wifi_password = g_current.wifi_password;
        }
        if (next.soniox_key.empty()) next.soniox_key = g_current.soniox_key;
        next.anthropic_key = trim(form_field(body, "akey"));
        if (next.anthropic_key.empty() && form_field(body, "akey_remove") != "1") {
            next.anthropic_key = g_current.anthropic_key;
        }
    }
    if (next.wifi_ssid.empty() || next.wifi_ssid.size() > 32) {
        return send_json(req, "{\"message\":\"Choose a Wi-Fi network.\"}", "400 Bad Request");
    }
    if (!next.wifi_password.empty() && (next.wifi_password.size() < 8 || next.wifi_password.size() > 63)) {
        return send_json(req, "{\"message\":\"Wi-Fi passwords are 8 to 63 characters.\"}", "400 Bad Request");
    }
    if (next.soniox_key.empty()) {
        return send_json(req, "{\"message\":\"Paste your Soniox API key.\"}", "400 Bad Request");
    }

    if (mode == PortalMode::Setup) {
        set_state(PortalState::Testing, "Connecting…");
        xTaskCreate(apply_task, "portal_apply", 4096, new Settings(next), 5, nullptr);
    } else {
        // Already on Wi-Fi: testing other credentials would drop this page's
        // connection, so save and restart. If the new Wi-Fi fails, the
        // settings screen offers setup mode.
        if (!settings_save(next)) {
            set_state(PortalState::Failed, "Couldn't save the settings.");
        } else {
            set_state(PortalState::Done, "Saved. The device is restarting.");
            xTaskCreate(restart_soon, "restart", 2048, nullptr, 5, nullptr);
        }
    }
    return send_json(req, "{\"message\":\"ok\"}");
}

// Captive portal: send every other URL (phones' connectivity checks) to the page.
esp_err_t redirect_get(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    return httpd_resp_send(req, nullptr, 0);
}

bool start_server(bool captive)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.max_uri_handlers = 8;
    cfg.lru_purge_enable = true;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    if (httpd_start(&g_server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "http server failed to start");
        return false;
    }
    const httpd_uri_t uris[] = {
        {"/", HTTP_GET, page_get, nullptr},
        {"/info", HTTP_GET, info_get, nullptr},
        {"/scan", HTTP_GET, scan_get, nullptr},
        {"/status", HTTP_GET, status_get, nullptr},
        {"/save", HTTP_POST, save_post, nullptr},
    };
    for (const auto &u : uris) httpd_register_uri_handler(g_server, &u);
    if (captive) {
        const httpd_uri_t any = {"/*", HTTP_GET, redirect_get, nullptr};
        httpd_register_uri_handler(g_server, &any);
    }
    return true;
}

// ---- captive DNS: answer every A query with 192.168.4.1 ---------------------------

void dns_task(void *)
{
    const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(53);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (sock < 0 || bind(sock, (sockaddr *)&addr, sizeof(addr)) != 0) {
        ESP_LOGE(TAG, "dns: bind failed");
        if (sock >= 0) close(sock);
        vTaskDelete(nullptr);
    }
    timeval tv = {.tv_sec = 1, .tv_usec = 0};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    uint8_t buf[512];
    while (g_dns_run) {
        sockaddr_in from = {};
        socklen_t flen = sizeof(from);
        const int n = recvfrom(sock, buf, sizeof(buf) - 16, 0, (sockaddr *)&from, &flen);
        if (n < 12) continue;
        if ((buf[2] & 0x80) || buf[4] != 0 || buf[5] != 1) continue;  // queries with one question
        // Walk the question name.
        int p = 12;
        while (p < n && buf[p] != 0) p += buf[p] + 1;
        if (p + 5 > n) continue;
        const uint16_t qtype = (buf[p + 1] << 8) | buf[p + 2];
        int len = p + 5;  // end of question
        buf[2] = 0x81;    // response, recursion desired
        buf[3] = 0x80;    // recursion available, no error
        buf[6] = 0;
        buf[7] = 0;
        buf[8] = buf[9] = buf[10] = buf[11] = 0;  // no authority/additional
        if (qtype == 1) {
            buf[7] = 1;
            const uint8_t answer[] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 192, 168, 4, 1};
            memcpy(buf + len, answer, sizeof(answer));
            len += sizeof(answer);
        }
        sendto(sock, buf, len, 0, (sockaddr *)&from, flen);
    }
    close(sock);
    g_dns_task = nullptr;
    vTaskDelete(nullptr);
}

}  // namespace

void portal_start_setup(const Settings &current)
{
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    char ssid[24];
    snprintf(ssid, sizeof(ssid), "KJV-Cues-%02X%02X", mac[4], mac[5]);
    // No look-alike characters: it may be typed from the screen.
    const std::string password = random_string("abcdefghjkmnpqrstuvwxyz23456789", 10);
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_current = current;
        g_info = PortalInfo{};
        g_info.mode = PortalMode::Setup;
        g_info.ap_ssid = ssid;
        g_info.ap_password = password;
        g_info.url = "http://192.168.4.1/";
    }
    wifi_start_setup_ap(ssid, password);
    // Scan once up front; the phone isn't connected yet so nothing is disturbed.
    std::vector<ApInfo> nets = wifi_scan();
    ESP_LOGI(TAG, "found %u networks", (unsigned)nets.size());
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_scan = std::move(nets);
    }
    start_server(true);
    g_dns_run = true;
    xTaskCreate(dns_task, "dns", 3072, nullptr, 4, &g_dns_task);
}

bool portal_start_lan(const Settings &current)
{
    const std::string ip = wifi_ip();
    if (ip.empty()) return false;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_current = current;
        g_info = PortalInfo{};
        g_info.mode = PortalMode::Lan;
        g_info.url = "http://" + ip + "/";
        g_info.pin = random_string("0123456789", 6);
        g_bad_pins = 0;
        g_scan.clear();  // scanned on first request
    }
    if (!g_server && !start_server(false)) return false;
    ESP_LOGI(TAG, "settings page at http://%s/", ip.c_str());
    return true;
}

void portal_stop()
{
    if (g_server) {
        httpd_stop(g_server);
        g_server = nullptr;
    }
    g_dns_run = false;
    std::lock_guard<std::mutex> lock(g_mu);
    g_info = PortalInfo{};
}

PortalInfo portal_info()
{
    std::lock_guard<std::mutex> lock(g_mu);
    PortalInfo info = g_info;
    info.clients = wifi_ap_clients();
    return info;
}
