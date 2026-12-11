// Host (PC) tests for kjv_core: checks the C++ reader and text port against
// golden vectors produced by the TypeScript implementation.
//
//   npm run device-data && npm run device-golden && npm run test:device

#include <algorithm>
#include <cstdio>
#include <memory>
#include <optional>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "kjv/bible_data.h"
#include "kjv/engine.h"
#include "kjv/match.h"
#include "kjv/refs.h"
#include "kjv/text.h"

namespace {

int g_pass = 0, g_fail = 0;

template <typename A, typename B>
void expect_eq(const A &got, const B &want, const std::string &what)
{
    if (got == want) {
        g_pass++;
        return;
    }
    g_fail++;
    std::ostringstream os;
    os << "FAIL " << what << "\n  got:  " << got << "\n  want: " << want;
    std::fprintf(stderr, "%s\n", os.str().c_str());
}

std::vector<std::string> split(const std::string &line, char sep)
{
    std::vector<std::string> out;
    std::string cur;
    std::istringstream is(line);
    while (std::getline(is, cur, sep)) out.push_back(cur);
    return out;
}

std::string join(const std::vector<std::string> &v)
{
    std::string s;
    for (size_t i = 0; i < v.size(); i++) s += (i ? " " : "") + v[i];
    return s;
}

std::string fmt_ref(const kjv::VerseRef &r)
{
    return std::to_string(r.book) + " " + std::to_string(r.chapter) + " " + std::to_string(r.verse) + " " +
           std::to_string(r.end_verse);
}

bool kind_is(const std::vector<std::string> &f, const char *k)
{
    return !f.empty() && f[0] == k;
}

std::vector<uint8_t> read_file(const char *path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        std::fprintf(stderr, "cannot open %s\n", path);
        std::exit(2);
    }
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {});
}

}  // namespace

int main(int argc, char **argv)
{
    const char *bin = argc > 1 ? argv[1] : "data/kjv.bin";
    const char *golden = argc > 2 ? argv[2] : "data/golden.tsv";

    const std::vector<uint8_t> file = read_file(bin);
    kjv::BibleData data;
    std::string err;
    if (!data.open(file.data(), file.size(), &err)) {
        std::fprintf(stderr, "open failed: %s\n", err.c_str());
        return 2;
    }

    // Corruption must be caught by the CRC.
    {
        std::vector<uint8_t> bad = file;
        bad[bad.size() / 2] ^= 0x01;
        kjv::BibleData d2;
        std::string e2;
        expect_eq(d2.open(bad.data(), bad.size(), &e2), false, "corrupted file rejected");
        expect_eq(e2, std::string("CRC mismatch"), "corruption error message");
    }

    std::ifstream g(golden);
    if (!g) {
        std::fprintf(stderr, "cannot open %s\n", golden);
        return 2;
    }
    const kjv::RefFinder finder(data);
    std::unique_ptr<kjv::Engine> engine;
    std::string scenario;
    std::unique_ptr<kjv::Engine> claude_engine;
    std::string claude_scenario;

    std::string line;
    while (std::getline(g, line)) {
        if (line.empty()) continue;
        auto f = split(line, '\t');
        f.resize(std::max<size_t>(f.size(), 8));  // trailing empty fields
        if (kind_is(f, "claude") && (claude_engine == nullptr || claude_scenario != f[1])) {
            claude_engine = std::make_unique<kjv::Engine>(data);
            claude_engine->set_claude(true);
            claude_scenario = f[1];
        }
        const std::string &kind = f[0];
        if (kind == "meta") {
            expect_eq(data.verse_count(), (uint32_t)std::stoul(f[1]), "verse count");
            expect_eq(data.term_count(), (uint32_t)std::stoul(f[2]), "term count");
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.6f", data.avg_len());
            expect_eq(std::string(buf).substr(0, 6), f[3].substr(0, 6), "avg len");
        } else if (kind == "verse") {
            const int b = std::stoi(f[1]), c = std::stoi(f[2]), v = std::stoi(f[3]);
            const int32_t idx = std::stoi(f[4]);
            const std::string where = "verse " + f[1] + " " + f[2] + ":" + f[3];
            expect_eq(data.verse_index(b, c, v), idx, where + " index");
            expect_eq(std::string(data.verse_text(idx)), f[5], where + " text");
            const kjv::VerseRef r = data.ref_of(idx);
            expect_eq((int)r.book * 1000000 + r.chapter * 1000 + r.verse, b * 1000000 + c * 1000 + v,
                      where + " ref_of");
        } else if (kind == "len") {
            expect_eq((int)data.verse_len(std::stoul(f[1])), std::stoi(f[2]), "verse len " + f[1]);
        } else if (kind == "term") {
            const kjv::Posting p = data.postings(f[1]);
            expect_eq(p.count, (uint32_t)std::stoul(f[2]), "df of " + f[1]);
            if (p.count) {
                expect_eq((int)p.docs[0], std::stoi(f[3]), "first doc of " + f[1]);
                expect_eq((int)p.tfs[0], std::stoi(f[4]), "first tf of " + f[1]);
                expect_eq((int)p.docs[p.count - 1], std::stoi(f[5]), "last doc of " + f[1]);
            }
        } else if (kind == "stop") {
            expect_eq(data.is_stopword(f[1]) ? 1 : 0, std::stoi(f[2]), "stopword " + f[1]);
        } else if (kind == "stem") {
            expect_eq(kjv::stem(f[1], data), f[2], "stem " + f[1]);
        } else if (kind == "terms") {
            expect_eq(join(kjv::terms(f[1], data)), f.size() > 2 ? f[2] : std::string(), "terms of: " + f[1]);
        } else if (kind == "topic") {
            const uint32_t i = std::stoul(f[1]);
            const kjv::TopicView t = data.topic(i);
            expect_eq(std::string(t.id), f[2], "topic id " + f[1]);
            expect_eq(std::string(t.label), f[3], "topic label " + f[2]);
            expect_eq(t.trigger_count, (uint32_t)std::stoul(f[4]), "trigger count " + f[2]);
            expect_eq(std::string(data.topic_trigger(i, 0)), f[5], "first trigger " + f[2]);
            const kjv::VerseRef r = data.topic_ref(i, 0);
            const std::string want = f[6] + " " + f[7] + ":" + f[8] + "-" + f[9];
            const std::string got = std::to_string(r.book) + " " + std::to_string(r.chapter) + ":" +
                                    std::to_string(r.verse) + "-" + std::to_string(r.end_verse);
            expect_eq(got, want, "first ref " + f[2]);
        } else if (kind == "digit") {
            expect_eq(kjv::digitize_numbers(f[1]), f[2], "digitize: " + f[1]);
        } else if (kind == "refs") {
            std::string got;
            for (const kjv::SpokenRef &r : finder.find(f[1])) {
                got += (got.empty() ? "" : " | ") + fmt_ref(r.ref) + "@" + std::to_string(r.index);
            }
            expect_eq(got, f[2], "refs: " + f[1]);
        } else if (kind == "topics") {
            std::string got;
            for (const kjv::TopicHit &h : kjv::match_topics(f[1], data)) {
                got += (got.empty() ? "" : " ") + std::to_string(h.topic) + ":" + std::to_string(h.hits);
            }
            expect_eq(got, f[2], "topics: " + f[1]);
        } else if (kind == "search") {
            std::string got;
            for (const kjv::SearchHit &h : kjv::search(f[1], data, 5, 2)) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%u:%.6f:%d", (unsigned)h.verse, h.score, h.matched);
                got += (got.empty() ? "" : " ") + std::string(buf);
            }
            expect_eq(got, f[2], "search: " + f[1]);
        } else if (kind == "parse") {
            const std::optional<kjv::VerseRef> r = kjv::parse_ref(f[1], data);
            expect_eq(r ? fmt_ref(*r) : std::string(), f[2], "parse: " + f[1]);
        } else if (kind == "claude") {
            const int64_t now = std::stoll(f[2]);
            std::optional<kjv::ClaudeAsk> ask;
            std::string got;
            auto add = [&](const std::vector<kjv::Suggestion> &v) {
                for (const kjv::Suggestion &s : v) {
                    got += (got.empty() ? "" : " ; ") + s.passage.label + "|" + kjv::source_name(s.source) + "|" + s.reason;
                }
            };
            add(claude_engine->add_final(f[3], now, &ask));
            std::string asked;
            if (ask) {
                asked = ask->transcript + "|";
                for (size_t i = 0; i < ask->shown.size(); i++) asked += (i ? ";" : "") + ask->shown[i];
                if (f[4] == "!error") {
                    claude_engine->claude_failed(now);
                } else {
                    std::vector<kjv::ClaudePick> picks;
                    std::string rest = f[4];
                    while (!rest.empty()) {
                        const size_t cut = rest.find(";;");
                        const std::string item = rest.substr(0, cut);
                        const size_t bar = item.find('|');
                        picks.push_back({item.substr(0, bar), item.substr(bar + 1)});
                        rest = cut == std::string::npos ? "" : rest.substr(cut + 2);
                    }
                    add(claude_engine->claude_done(picks, now));
                }
            }
            const std::string where = "claude " + f[1] + " @" + f[2];
            expect_eq(asked, f[5], where + " ask");
            expect_eq(got, f[6], where + " suggestions");
        } else if (kind == "engine") {
            if (!engine || scenario != f[1]) {
                engine = std::make_unique<kjv::Engine>(data);
                scenario = f[1];
            }
            std::string got;
            for (const kjv::Suggestion &s : engine->add_final(f[3], std::stoll(f[2]))) {
                got += (got.empty() ? "" : " ; ") + s.passage.label + "|" + kjv::source_name(s.source) + "|" + s.reason;
            }
            expect_eq(got, f[4], "engine " + f[1] + " @" + f[2] + ": " + f[3]);
        } else {
            std::fprintf(stderr, "unknown golden record: %s\n", kind.c_str());
            g_fail++;
        }
    }

    // Spot checks independent of the golden file.
    expect_eq(std::string(data.book_name(42)), std::string("John"), "book 42 name");
    expect_eq(data.chapter_count(18), 150, "Psalms chapters");
    expect_eq(data.verse_index(0, 1, 32), (int32_t)-1, "Genesis 1:32 doesn't exist");

    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
