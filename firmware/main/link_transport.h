#pragma once

// Transport for the KJV Cues link (protocol in link_proto.h): UDP on the
// local network plus ESP-NOW, behind one receive queue. Shared byte for byte
// by both firmwares, like link_proto.h.
//
// Why both: a mesh network puts the two boards on access points on
// different radio channels, where ESP-NOW can't reach but UDP can; a phone
// hotspot or guest network may block device-to-device UDP, where ESP-NOW
// still works if both are on the same channel. Packets carry the sender's
// MAC, so it doesn't matter which way one arrives.

#include <cstring>
#include <string>

#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_now.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "link_proto.h"
#include "lwip/sockets.h"

namespace kjvlink {

struct Packet {
    uint32_t ip;   // sender's IPv4 (network order) if it came by UDP, else 0
    uint16_t len;
    uint8_t data[kMaxPacket];
};

// Where a peer can be reached, learned from what it sends.
struct Peer {
    uint8_t mac[6] = {};
    uint32_t ip = 0;       // network order
    int64_t udp_at = 0;    // last heard by UDP (ms)
    int64_t now_at = 0;    // last heard by ESP-NOW (ms)
};

inline int64_t now_ms()
{
    return esp_timer_get_time() / 1000;
}

inline QueueHandle_t g_rx_queue;  // Packet* (the receiver frees)
inline int g_sock = -1;

inline void push(const uint8_t *data, int len, uint32_t ip)
{
    if (len <= (int)sizeof(Header) || len > (int)kMaxPacket || !g_rx_queue) return;
    auto *p = static_cast<Packet *>(malloc(sizeof(Packet)));
    if (!p) return;
    p->ip = ip;
    p->len = (uint16_t)len;
    memcpy(p->data, data, len);
    if (xQueueSend(g_rx_queue, &p, 0) != pdTRUE) free(p);
}

inline void on_espnow_recv(const esp_now_recv_info_t *, const uint8_t *data, int len)
{
    push(data, len, 0);
}

inline void udp_task(void *)
{
    static uint8_t buf[kMaxPacket];
    for (;;) {
        sockaddr_in from = {};
        socklen_t from_len = sizeof(from);
        const int n = recvfrom(g_sock, buf, sizeof(buf), 0, reinterpret_cast<sockaddr *>(&from), &from_len);
        if (n > 0) {
            push(buf, n, from.sin_addr.s_addr);
        } else {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}

// Start both (Wi-Fi must be started). Received packets go to the queue.
inline bool transport_start(const char *tag)
{
    esp_read_mac(g_own_mac, ESP_MAC_WIFI_STA);
    g_rx_queue = xQueueCreate(12, sizeof(Packet *));

    bool any = false;
    if (esp_now_init() == ESP_OK) {
        esp_now_register_recv_cb(on_espnow_recv);
        esp_now_peer_info_t bc = {};
        memset(bc.peer_addr, 0xFF, 6);
        bc.ifidx = WIFI_IF_STA;
        esp_now_add_peer(&bc);
        any = true;
    } else {
        ESP_LOGW(tag, "ESP-NOW unavailable");
    }

    g_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (g_sock >= 0) {
        int yes = 1;
        setsockopt(g_sock, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
        setsockopt(g_sock, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(kUdpPort);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(g_sock, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0) {
            xTaskCreatePinnedToCoreWithCaps(udp_task, "link_udp", 3072, nullptr, 5, nullptr, 0, MALLOC_CAP_SPIRAM);
            any = true;
        } else {
            ESP_LOGW(tag, "UDP bind failed");
            close(g_sock);
            g_sock = -1;
        }
    }
    ESP_LOGI(tag, "link up (%02x:%02x:%02x:%02x:%02x:%02x): UDP port %u%s", g_own_mac[0], g_own_mac[1],
             g_own_mac[2], g_own_mac[3], g_own_mac[4], g_own_mac[5], kUdpPort, any ? " + ESP-NOW" : "");
    return any;
}

// Note where a packet from `peer` came from.
inline void transport_heard(Peer &peer, const Packet &p)
{
    if (p.ip) {
        peer.ip = p.ip;
        peer.udp_at = now_ms();
    } else {
        peer.now_at = now_ms();
    }
}

inline void udp_send(uint32_t ip, const std::string &bytes)
{
    if (g_sock < 0) return;
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_port = htons(kUdpPort);
    to.sin_addr.s_addr = ip;
    sendto(g_sock, bytes.data(), bytes.size(), 0, reinterpret_cast<sockaddr *>(&to), sizeof(to));
}

inline void espnow_send(const uint8_t *mac, const std::string &bytes)
{
    if (!esp_now_is_peer_exist(mac)) {
        esp_now_peer_info_t peer = {};
        memcpy(peer.peer_addr, mac, 6);
        peer.ifidx = WIFI_IF_STA;
        esp_now_add_peer(&peer);
    }
    esp_now_send(mac, reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size());
}

// To one peer, by whichever way it has been heard from lately (both if
// neither, or both recently).
inline void transport_send(const Peer &peer, const std::string &bytes)
{
    const int64_t now = now_ms();
    const bool udp = peer.ip && now - peer.udp_at < kPeerTimeoutMs;
    const bool espnow = now - peer.now_at < kPeerTimeoutMs;
    if (udp || !espnow) {
        if (peer.ip) udp_send(peer.ip, bytes);
    }
    if (espnow || !udp) espnow_send(peer.mac, bytes);
}

// ---- discovery ----
//
// Networks differ in what they pass between devices: some drop broadcasts
// between mesh access points, some drop multicast, some block device-to-
// device traffic entirely. HELLO / PROBE go every way at once, each tagged
// with how it was sent; whichever arrives first links the boards.

constexpr uint32_t kMulticastGroup = 0xEFFF2F0B;  // 239.255.47.11

// This board's IPv4 address and netmask (network order); false before DHCP.
inline bool own_ip(uint32_t *ip, uint32_t *mask)
{
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t info;
    if (!netif || esp_netif_get_ip_info(netif, &info) != ESP_OK || info.ip.addr == 0) return false;
    *ip = info.ip.addr;
    *mask = info.netmask.addr;
    return true;
}

inline void join_multicast()
{
    static uint32_t joined_on = 0;
    uint32_t ip, mask;
    if (g_sock < 0 || !own_ip(&ip, &mask) || joined_on == ip) return;
    ip_mreq req = {};
    req.imr_multiaddr.s_addr = htonl(kMulticastGroup);
    req.imr_interface.s_addr = ip;
    if (setsockopt(g_sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, &req, sizeof(req)) == 0) joined_on = ip;
}

using MakeAnnounce = std::string (*)(Via via);

// Everyone, every way: limited and subnet broadcast, multicast, ESP-NOW.
inline void transport_announce(MakeAnnounce make)
{
    join_multicast();
    uint32_t ip, mask;
    if (own_ip(&ip, &mask)) {
        udp_send(htonl(INADDR_BROADCAST), make(Via::Broadcast));
        udp_send((ip & mask) | ~mask, make(Via::SubnetBroadcast));
        udp_send(htonl(kMulticastGroup), make(Via::Multicast));
    }
    static const uint8_t kAll[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const std::string b = make(Via::EspNow);
    esp_now_send(kAll, reinterpret_cast<const uint8_t *>(b.data()), b.size());
}

// Unicast to every address of the local /24 (at most), a few per call, then
// a pause. Reaches a display on networks that drop every kind of broadcast
// but still route unicast between devices.
struct Sweep {
    uint32_t next = 1;
    int64_t resume_at = 0;
};

inline void transport_sweep(Sweep &sw, MakeAnnounce make, int per_call = 8, int pause_ms = 20000)
{
    const int64_t now = now_ms();
    if (now < sw.resume_at) return;
    uint32_t ip, mask;
    if (!own_ip(&ip, &mask)) return;
    const uint32_t host_mask = ntohl(~mask) > 255 ? 255 : ntohl(~mask);  // a /24 at most
    const uint32_t base = ntohl(ip) & ~host_mask;
    const std::string bytes = make(Via::Sweep);
    for (int i = 0; i < per_call; i++) {
        if (sw.next >= host_mask) {  // done (skip .0 and the broadcast address)
            sw.next = 1;
            sw.resume_at = now + pause_ms;
            return;
        }
        const uint32_t target = htonl(base | sw.next++);
        if (target != ip) udp_send(target, bytes);
    }
}

}  // namespace kjvlink
