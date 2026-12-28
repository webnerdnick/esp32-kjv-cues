#pragma once

// KJV Cues remote-mic link. An AMOLED board (1.8 or 2.06) listens and
// transcribes with Soniox; the 7" display finds verses and shows them. This
// file and link_transport.h are shared, byte for byte, by both firmwares
// (esp32-7-touch/main and kjv-cues-esp32/firmware/main): change both or neither.
//
// Packets go over UDP on the local network (works across mesh access points
// on different channels) and over ESP-NOW (works where the network blocks
// device-to-device traffic, if both are on the same channel). Each carries
// the sender's Wi-Fi MAC, so a packet means the same thing whichever way it
// came; repeats are harmless (see below).
//
//   display -> everyone   HELLO     every 2 s: "a display is here"
//   mic     -> everyone   PROBE     while unlinked: "any display?" (answered by HELLO)
//   mic     -> display    STATE     on change, at least every second
//   mic     -> display    SEGMENT   each committed sentence (fed to the verse engine)
//   display -> mic        COMMAND   Listen / Stop
//
// The mic sends to the display it paired with, unicast, so the radio
// acknowledges and retries each packet. STATE carries the whole visible
// transcript tail, so a lost one is simply replaced by the next. SEGMENT
// ids let the display drop copies it has already seen. COMMAND is idempotent.

#include <cstdint>
#include <cstring>
#include <string>

namespace kjvlink {

constexpr char kMagic[4] = {'K', 'J', 'V', 'L'};
constexpr uint8_t kVersion = 2;
constexpr uint16_t kUdpPort = 47011;
constexpr size_t kMaxPacket = 1400;        // ESP-NOW v2 allows 1470
constexpr size_t kMaxFinalTail = 600;      // transcript tail carried in STATE
constexpr size_t kMaxInterim = 300;
constexpr size_t kMaxDetail = 96;
constexpr int kHelloEveryMs = 2000;
constexpr int kStateEveryMs = 1000;        // heartbeat when nothing changes
constexpr int kPeerTimeoutMs = 6000;       // nothing heard for this long: gone

enum class Type : uint8_t { Hello = 1, State = 2, Segment = 3, Command = 4, Probe = 5 };

// How a HELLO or PROBE was sent (its one payload byte), for the logs: which
// discovery path a network lets through.
enum class Via : uint8_t { Broadcast = 0, SubnetBroadcast = 1, Multicast = 2, Remembered = 3, Sweep = 4, Reply = 5,
                           EspNow = 6 };
inline const char *via_name(uint8_t v)
{
    static const char *const kNames[] = {"broadcast", "subnet broadcast", "multicast", "remembered address",
                                         "address sweep", "reply", "ESP-NOW"};
    return v < 7 ? kNames[v] : "?";
}

struct __attribute__((packed)) Header {
    char magic[4];
    uint8_t version;
    Type type;
    uint8_t mac[6];  // sender's Wi-Fi station MAC: who this is from
};

// This board's station MAC, put in every header. Set once by the transport.
inline uint8_t g_own_mac[6];

// Mirrors the mic board's live state (live.h). stt/net use the SttState /
// NetState numbering, which both firmwares share.
struct State {
    bool listening = false;
    uint8_t stt = 0;
    uint8_t net = 0;
    int8_t level_db = -90;
    std::string board;    // "1.8" / "2.06"
    std::string detail;   // status line
    std::string final_tail;
    std::string interim;
};

// ---- encoding: a byte buffer, strings as u16 length + bytes ----

class Writer {
public:
    explicit Writer(Type t)
    {
        Header h;
        memcpy(h.magic, kMagic, 4);
        h.version = kVersion;
        h.type = t;
        memcpy(h.mac, g_own_mac, 6);
        buf_.append(reinterpret_cast<const char *>(&h), sizeof(h));
    }
    void u8(uint8_t v) { buf_.push_back(static_cast<char>(v)); }
    void u32(uint32_t v) { buf_.append(reinterpret_cast<const char *>(&v), 4); }
    void str(const std::string &s, size_t max)
    {
        const uint16_t n = static_cast<uint16_t>(s.size() < max ? s.size() : max);
        buf_.append(reinterpret_cast<const char *>(&n), 2);
        // Keep the end of an over-long string: that's the newest text.
        buf_.append(s, s.size() - n, n);
    }
    const std::string &bytes() const { return buf_; }

private:
    std::string buf_;
};

class Reader {
public:
    Reader(const uint8_t *data, size_t len) : p_(data), end_(data + len) {}
    // Checks magic and version; returns the type (and the sender's MAC),
    // or 0 if not ours.
    uint8_t header(uint8_t *mac = nullptr)
    {
        if ((size_t)(end_ - p_) < sizeof(Header)) return 0;
        Header h;
        memcpy(&h, p_, sizeof(h));
        p_ += sizeof(h);
        if (memcmp(h.magic, kMagic, 4) != 0 || h.version != kVersion) return 0;
        if (mac) memcpy(mac, h.mac, 6);
        return static_cast<uint8_t>(h.type);
    }
    bool u8(uint8_t *v)
    {
        if (p_ + 1 > end_) return false;
        *v = *p_++;
        return true;
    }
    bool u32(uint32_t *v)
    {
        if (p_ + 4 > end_) return false;
        memcpy(v, p_, 4);
        p_ += 4;
        return true;
    }
    bool str(std::string *s)
    {
        uint16_t n;
        if (p_ + 2 > end_) return false;
        memcpy(&n, p_, 2);
        p_ += 2;
        if (p_ + n > end_) return false;
        s->assign(reinterpret_cast<const char *>(p_), n);
        p_ += n;
        return true;
    }

private:
    const uint8_t *p_;
    const uint8_t *end_;
};

inline std::string encode_state(const State &s)
{
    Writer w(Type::State);
    w.u8(s.listening);
    w.u8(s.stt);
    w.u8(s.net);
    w.u8(static_cast<uint8_t>(s.level_db));
    w.str(s.board, 16);
    w.str(s.detail, kMaxDetail);
    w.str(s.final_tail, kMaxFinalTail);
    w.str(s.interim, kMaxInterim);
    return w.bytes();
}

inline bool decode_state(Reader &r, State *s)
{
    uint8_t listening, level;
    if (!r.u8(&listening) || !r.u8(&s->stt) || !r.u8(&s->net) || !r.u8(&level)) return false;
    s->listening = listening != 0;
    s->level_db = static_cast<int8_t>(level);
    return r.str(&s->board) && r.str(&s->detail) && r.str(&s->final_tail) && r.str(&s->interim);
}

inline std::string encode_segment(uint32_t id, const std::string &text)
{
    Writer w(Type::Segment);
    w.u32(id);
    w.str(text, kMaxPacket - 16);
    return w.bytes();
}

inline std::string encode_command(bool listening)
{
    Writer w(Type::Command);
    w.u8(listening);
    return w.bytes();
}

inline std::string encode_hello(Via via)
{
    Writer w(Type::Hello);
    w.u8(static_cast<uint8_t>(via));
    return w.bytes();
}

inline std::string encode_probe(Via via)
{
    Writer w(Type::Probe);
    w.u8(static_cast<uint8_t>(via));
    return w.bytes();
}

}  // namespace kjvlink
