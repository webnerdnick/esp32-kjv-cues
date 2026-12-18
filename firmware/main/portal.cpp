#include "portal.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "clock.h"
#include "transcript.h"
#include "wifi.h"

static const char *TAG = "portal";

namespace {

std::mutex g_mu;
PortalInfo g_info;    // guarded by g_mu
Settings g_current;   // guarded by g_mu
std::vector<ApInfo> g_scan;  // guarded by g_mu
int g_bad_pins = 0;
std::string g_token;  // download access after the PIN; guarded by g_mu
httpd_handle_t g_server;
TaskHandle_t g_dns_task;
volatile bool g_dns_run;
std::atomic<bool> g_rejoining{false};  // setup mode: trying a saved network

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
h1{font-size:22px;color:#f0c860;margin:0 0 4px}h2{font-size:18px;color:#f0c860;margin:36px 0 4px}
.file{display:flex;justify-content:space-between;padding:12px 0;border-bottom:1px solid #2a2a2a}.file a{color:#8cf;text-decoration:none}p.sub{color:#999;margin:0 0 20px}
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
<input id="pin" name="pin" inputmode="numeric" autocomplete="off" maxlength="6"></div>
<input type="hidden" id="tz" name="tz"><input type="hidden" id="tzname" name="tzname">
<div id="savedbox" style="display:none"><label>Saved Wi-Fi networks</label><div id="saved"></div>
<div class="small">It joins the strongest one in range. Up to 5 are kept.</div></div>
<label id="netlabel">Wi-Fi network (2.4 GHz)</label>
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
<div id="tsec" style="display:none"><h2>Transcripts</h2>
<p class="sub" id="tsub">Saved on the device's microSD card, one file a day.</p>
<button id="tbtn" type="button" style="background:#2e5e9e;margin-top:8px">Show transcripts</button>
<div id="tmsg" class="small"></div><div id="tlist"></div></div>
<script>
const $=id=>document.getElementById(id);let info={};
// POSIX TZ string for the device, worked out from this browser's time zone.
function tzPosix(){const y=new Date().getFullYear(),off=t=>-new Date(t).getTimezoneOffset();
 const hm=m=>{const w=-m,a=Math.abs(w);return (w<0?'-':'')+Math.floor(a/60)+(a%60?':'+String(a%60).padStart(2,'0'):'')};
 const jan=off(Date.UTC(y,0,1)),jul=off(Date.UTC(y,6,1));if(jan===jul)return 'STD'+hm(jan);
 const std=Math.min(jan,jul),dst=Math.max(jan,jul);
 const change=(a,b)=>{let p=off(Date.UTC(y,0,1));for(let t=Date.UTC(y,0,1);t<Date.UTC(y+1,0,1);t+=36e5){const o=off(t);if(p===a&&o===b)return t;p=o}};
 const rule=(t,before)=>{const d=new Date(t+before*6e4),m=d.getUTCMonth()+1,day=d.getUTCDate();
  const dim=new Date(Date.UTC(y,m,0)).getUTCDate(),h=d.getUTCHours();
  return 'M'+m+'.'+(day+7>dim?5:Math.ceil(day/7))+'.'+d.getUTCDay()+(h===2?'':'/'+h)};
 return 'STD'+hm(std)+'DST'+(dst-std===60?'':hm(dst))+','+rule(change(std,dst),std)+','+rule(change(dst,std),dst)}
try{$('tz').value=tzPosix();$('tzname').value=Intl.DateTimeFormat().resolvedOptions().timeZone||''}catch(e){}
function kb(n){return n<1024?n+' bytes':(n/1024).toFixed(n<10240?1:0)+' KB'}
async function transcripts(){$('tmsg').textContent='Loading…';$('tlist').innerHTML='';
 const body=new URLSearchParams({pin:$('pin').value,tz:$('tz').value,tzname:$('tzname').value});
 const r=await fetch('/unlock',{method:'POST',body});const j=await r.json();
 if(!r.ok){$('tmsg').textContent=j.message;return}
 const l=await (await fetch('/files?t='+j.token)).json();
 if(!l.card){$('tmsg').textContent='No microSD card in the device.';return}
 $('tmsg').textContent=l.files.length?'':(l.enabled?'No transcripts yet.':'No transcripts yet. Switch on "Save transcripts" in the device settings.');
 for(const f of l.files){const d=document.createElement('div');d.className='file';
  const a=document.createElement('a');a.href='/dl?t='+j.token+'&f='+encodeURIComponent(f.name);a.download='KJV Cues '+f.name;a.textContent=f.name.replace('.txt','');
  const s=document.createElement('span');s.className='small';s.style.margin=0;s.textContent=kb(f.size);d.append(a,s);$('tlist').appendChild(d)}}
$('tbtn').onclick=()=>transcripts().catch(e=>$('tmsg').textContent='Could not reach the device: '+e);
function msg(t,c){const m=$('msg');m.textContent=t;m.className=c;m.style.display=t?'block':'none'}
function saved(n){return (info.saved||[]).find(w=>w.ssid===n)}
function pick(){const v=$('nets').value;$('ssid').style.display=v==='__other__'?'block':'none';if(v!=='__other__')$('ssid').value=v;
 const w=saved(v);$('pwhint').textContent=(w&&w.password)?' Leave blank to keep the saved password.':''}
function showSaved(){const l=info.saved||[];$('savedbox').style.display=l.length?'block':'none';
 $('netlabel').textContent=l.length?'Add a Wi-Fi network (2.4 GHz)':'Wi-Fi network (2.4 GHz)';$('saved').innerHTML='';
 for(const w of l){const d=document.createElement('div');d.className='file';
  const n=document.createElement('span');n.textContent=w.ssid+(w.ssid===info.joined?'  (connected)':'');
  const b=document.createElement('button');b.type='button';b.textContent='Forget';
  b.style.cssText='margin:0;width:auto;padding:6px 14px;font-size:14px;background:#7a2828';
  b.onclick=()=>forget(w.ssid);d.append(n,b);$('saved').appendChild(d)}}
async function forget(n){if(!confirm('Forget '+n+'?'))return;
 const r=await fetch('/forget',{method:'POST',body:new URLSearchParams({pin:$('pin').value,ssid:n})});const j=await r.json();
 if(!r.ok){msg(j.message,'err');return}info.saved=j.saved;showSaved();pick();msg(n+' forgotten.','ok')}
async function load(){
 info=await (await fetch('/info')).json();
 $('pinbox').style.display=info.need_pin?'block':'none';
 $('tsec').style.display=info.need_pin?'block':'none';
 $('keyhint').textContent=info.key_hint?('Saved key: '+info.key_hint+'. Leave blank to keep it.'):'Paste the key from console.soniox.com.';
 $('akeyhint').textContent=info.akey_hint?('Saved key: '+info.akey_hint+'. Leave blank to keep it.'):'For Claude suggestions (Haiku). From console.anthropic.com. Leave blank for offline suggestions only.';
 $('akeyrm').style.display=info.akey_hint?'block':'none';showSaved();
 const nets=await (await fetch('/scan')).json();const s=$('nets');s.innerHTML='';
 const names=nets.map(n=>n.ssid);for(const w of [...(info.saved||[])].reverse())if(!names.includes(w.ssid))nets.unshift({ssid:w.ssid,rssi:null});
 for(const n of nets){const o=document.createElement('option');o.value=n.ssid;
  o.textContent=n.ssid+(n.rssi==null?'':n.rssi>-60?'  ▂▄▆█':n.rssi>-70?'  ▂▄▆':n.rssi>-80?'  ▂▄':'  ▂')+(n.open?'  (open)':'');s.appendChild(o)}
 const o=document.createElement('option');o.value='__other__';o.textContent='Other…';s.appendChild(o);
 if(info.ssid)s.value=info.ssid;pick()}
$('nets').onchange=pick;$('show').onchange=()=>$('pw').type=$('show').checked?'text':'password';
async function poll(){for(;;){await new Promise(r=>setTimeout(r,1000));
 let st;try{st=await (await fetch('/status')).json()}catch(e){msg('Waiting for the device… (if this page stops responding, rejoin the KJV-Cues network or check the device screen)','busy');continue}
 if(st.state==='testing'){msg(st.message||'Connecting…','busy');continue}
 if(st.state==='done'){msg(st.message,'ok');$('save').disabled=false;$('pw').value='';
  try{const i=await (await fetch('/info')).json();info.saved=i.saved;showSaved();pick()}catch(e){}return}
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

// Saved networks for the page: names only, and whether a password is kept.
std::string saved_json()
{
    std::string j = "[";
    for (const WifiNetwork &w : settings_networks()) {
        if (j.size() > 1) j += ",";
        j += "{\"ssid\":\"" + json_escape(w.ssid) + "\",\"password\":" + (w.password.empty() ? "false" : "true") + "}";
    }
    return j + "]";
}

esp_err_t info_get(httpd_req_t *req)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const bool has_key = !g_current.soniox_key.empty();
    std::string j = "{\"ssid\":\"" + json_escape(g_current.wifi_ssid) + "\",\"joined\":\"" +
                    json_escape(wifi_ssid()) + "\",\"saved\":" + saved_json() + ",\"key_hint\":\"" +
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

bool read_body(httpd_req_t *req, std::string &body)
{
    if (req->content_len > 2048) return false;
    body.assign(req->content_len, '\0');
    size_t got = 0;
    while (got < body.size()) {
        const int r = httpd_req_recv(req, body.data() + got, body.size() - got);
        if (r <= 0) return false;
        got += r;
    }
    return true;
}

// Under g_mu. LAN mode only; five wrong tries change the PIN.
bool pin_ok(const std::string &pin)
{
    if (pin == g_info.pin) return true;
    if (++g_bad_pins >= 5) {
        g_info.pin = random_string("0123456789", 6);  // stop guessing
        g_bad_pins = 0;
    }
    return false;
}

// The browser's time zone, sent with each form.
void take_tz(const std::string &body)
{
    const std::string tz = form_field(body, "tz");
    if (!tz.empty()) clock_set_tz(tz, form_field(body, "tzname"));
}

// ---- transcripts (LAN mode, after the PIN) -----------------------------------------

esp_err_t unlock_post(httpd_req_t *req)
{
    std::string body;
    if (!read_body(req, body)) return send_json(req, "{\"message\":\"Bad request\"}", "400 Bad Request");
    std::string token;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_info.mode != PortalMode::Lan) return send_json(req, "{\"message\":\"Not available\"}", "403 Forbidden");
        if (!pin_ok(form_field(body, "pin"))) {
            return send_json(req, "{\"message\":\"Enter the PIN shown on the device screen.\"}", "403 Forbidden");
        }
        if (g_token.empty()) g_token = random_string("abcdefghijkmnpqrstuvwxyz0123456789", 24);
        token = g_token;
    }
    take_tz(body);
    return send_json(req, "{\"token\":\"" + token + "\"}");
}

// Query parameter, or "" if missing.
std::string query(httpd_req_t *req, const char *key)
{
    char q[128];
    char v[64];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK) return {};
    if (httpd_query_key_value(q, key, v, sizeof(v)) != ESP_OK) return {};
    return url_decode(v);
}

bool token_ok(httpd_req_t *req)
{
    const std::string t = query(req, "t");
    std::lock_guard<std::mutex> lock(g_mu);
    return g_info.mode == PortalMode::Lan && !g_token.empty() && t == g_token;
}

esp_err_t files_get(httpd_req_t *req)
{
    if (!token_ok(req)) return send_json(req, "{\"message\":\"Enter the PIN again\"}", "403 Forbidden");
    const std::vector<TranscriptFile> files = transcript_files();
    std::string j = std::string("{\"card\":") + (transcript_card_present() ? "true" : "false") +
                    ",\"enabled\":" + (transcript_enabled() ? "true" : "false") + ",\"files\":[";
    for (size_t i = 0; i < files.size(); i++) {
        if (i) j += ",";
        j += "{\"name\":\"" + json_escape(files[i].name) + "\",\"size\":" + std::to_string(files[i].size) + "}";
    }
    return send_json(req, j + "]}");
}

bool send_chunk(const char *data, size_t len, void *ctx)
{
    return httpd_resp_send_chunk(static_cast<httpd_req_t *>(ctx), data, len) == ESP_OK;
}

esp_err_t dl_get(httpd_req_t *req)
{
    if (!token_ok(req)) return send_json(req, "{\"message\":\"Enter the PIN again\"}", "403 Forbidden");
    const std::string name = query(req, "f");
    bool listed = false;
    for (const TranscriptFile &f : transcript_files()) listed = listed || f.name == name;
    if (!listed) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "No such transcript");
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const std::string disp = "attachment; filename=\"KJV Cues " + name + "\"";
    httpd_resp_set_hdr(req, "Content-Disposition", disp.c_str());
    if (!transcript_send(name, send_chunk, req)) return ESP_FAIL;  // drops the connection
    return httpd_resp_send_chunk(req, nullptr, 0);
}

esp_err_t save_post(httpd_req_t *req)
{
    std::string body;
    if (!read_body(req, body)) return send_json(req, "{\"message\":\"Too long\"}", "400 Bad Request");

    Settings next;
    PortalMode mode;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        mode = g_info.mode;
        if (g_info.state == PortalState::Testing) {
            return send_json(req, "{\"message\":\"Still busy, one moment\"}", "409 Conflict");
        }
        if (mode == PortalMode::Lan) {
            if (!pin_ok(form_field(body, "pin"))) {
                return send_json(req, "{\"message\":\"Wrong PIN. Use the one on the device screen.\"}",
                                 "403 Forbidden");
            }
        }
        next.wifi_ssid = trim(form_field(body, "ssid"));
        next.wifi_password = form_field(body, "password");
        next.soniox_key = trim(form_field(body, "key"));
        // Blank means keep what's saved.
        if (next.wifi_password.empty()) {
            for (const WifiNetwork &w : settings_networks()) {
                if (w.ssid == next.wifi_ssid) next.wifi_password = w.password;
            }
        }
        if (next.soniox_key.empty()) next.soniox_key = g_current.soniox_key;
        next.anthropic_key = trim(form_field(body, "akey"));
        if (next.anthropic_key.empty() && form_field(body, "akey_remove") != "1") {
            next.anthropic_key = g_current.anthropic_key;
        }
    }
    // On Wi-Fi already (LAN), the network is optional: keys can change alone.
    if ((mode == PortalMode::Setup && next.wifi_ssid.empty()) || next.wifi_ssid.size() > 32) {
        return send_json(req, "{\"message\":\"Choose a Wi-Fi network.\"}", "400 Bad Request");
    }
    if (!next.wifi_password.empty() && (next.wifi_password.size() < 8 || next.wifi_password.size() > 63)) {
        return send_json(req, "{\"message\":\"Wi-Fi passwords are 8 to 63 characters.\"}", "400 Bad Request");
    }
    if (next.soniox_key.empty()) {
        return send_json(req, "{\"message\":\"Paste your Soniox API key.\"}", "400 Bad Request");
    }

    take_tz(body);
    if (mode == PortalMode::Setup && g_rejoining) {
        return send_json(req, "{\"message\":\"Still busy, one moment\"}", "409 Conflict");
    }
    if (mode == PortalMode::Setup) {
        set_state(PortalState::Testing, "Connecting…");
        xTaskCreate(apply_task, "portal_apply", 4096, new Settings(next), 5, nullptr);
    } else {
        // Already on Wi-Fi: testing another network would drop this page's
        // connection, so it's saved untested and joined when the current one
        // isn't around. New keys need a restart.
        bool keys_changed;
        {
            std::lock_guard<std::mutex> lock(g_mu);
            keys_changed = next.soniox_key != g_current.soniox_key || next.anthropic_key != g_current.anthropic_key;
        }
        if (!settings_save(next)) {
            set_state(PortalState::Failed, "Couldn't save the settings.");
        } else if (keys_changed) {
            set_state(PortalState::Done, "Saved. The device is restarting.");
            xTaskCreate(restart_soon, "restart", 2048, nullptr, 5, nullptr);
        } else {
            {
                std::lock_guard<std::mutex> lock(g_mu);
                g_current = next;
            }
            set_state(PortalState::Done, next.wifi_ssid.empty() || next.wifi_ssid == wifi_ssid()
                                             ? "Saved."
                                             : "Saved. KJV Cues joins " + next.wifi_ssid + " when it's in range.");
        }
    }
    return send_json(req, "{\"message\":\"ok\"}");
}

esp_err_t forget_post(httpd_req_t *req)
{
    std::string body;
    if (!read_body(req, body)) return send_json(req, "{\"message\":\"Too long\"}", "400 Bad Request");
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_info.mode == PortalMode::Lan && !pin_ok(form_field(body, "pin"))) {
            return send_json(req, "{\"message\":\"Wrong PIN. Use the one on the device screen.\"}", "403 Forbidden");
        }
    }
    const std::string ssid = form_field(body, "ssid");
    if (ssid.empty() || !settings_forget_network(ssid)) {
        return send_json(req, "{\"message\":\"Couldn't forget that network.\"}", "400 Bad Request");
    }
    return send_json(req, "{\"saved\":" + saved_json() + "}");
}

// Setup mode: while no phone is on the setup network, keep checking for a
// saved network; once one can be joined, restart into normal use. A network
// that fails (wrong password) waits 5 minutes before another try.
void rejoin_task(void *)
{
    std::map<std::string, int64_t> failed_at;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(30000));
        if (wifi_ap_clients() > 0) continue;  // don't disturb a phone mid-setup
        {
            std::lock_guard<std::mutex> lock(g_mu);
            if (g_info.state == PortalState::Testing || g_info.state == PortalState::Done) continue;
        }
        const std::vector<WifiNetwork> saved = settings_networks();
        if (saved.empty()) continue;
        const std::vector<ApInfo> nets = wifi_scan();
        {
            std::lock_guard<std::mutex> lock(g_mu);
            if (!nets.empty()) g_scan = nets;
        }
        const int64_t now = esp_timer_get_time();
        for (const ApInfo &ap : nets) {  // strongest first
            for (const WifiNetwork &w : saved) {
                if (w.ssid != ap.ssid) continue;
                auto it = failed_at.find(w.ssid);
                if (it != failed_at.end() && now - it->second < 5 * 60 * 1000000LL) continue;
                if (wifi_ap_clients() > 0) break;
                g_rejoining = true;
                ESP_LOGI(TAG, "saved network %s is in range: trying it", w.ssid.c_str());
                const std::string err = wifi_try_connect(w.ssid, w.password, 15000);
                g_rejoining = false;
                if (err.empty()) {
                    ESP_LOGI(TAG, "joined %s: restarting into normal use", w.ssid.c_str());
                    settings_network_used(w.ssid);
                    esp_restart();
                }
                ESP_LOGW(TAG, "%s: %s", w.ssid.c_str(), err.c_str());
                failed_at[w.ssid] = now;
            }
        }
    }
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
    cfg.max_uri_handlers = 12;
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
        {"/forget", HTTP_POST, forget_post, nullptr},
        {"/unlock", HTTP_POST, unlock_post, nullptr},
        {"/files", HTTP_GET, files_get, nullptr},
        {"/dl", HTTP_GET, dl_get, nullptr},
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
    xTaskCreate(rejoin_task, "rejoin", 4096, nullptr, 3, nullptr);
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
        g_token.clear();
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
