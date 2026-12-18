#include "kjv/match.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>

#include "kjv/text.h"

namespace kjv {

namespace {

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; }
bool is_word(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}
char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }
bool boundary(std::string_view s, size_t p)
{
    const bool before = p > 0 && is_word(s[p - 1]);
    const bool after = p < s.size() && is_word(s[p]);
    return before != after;
}

}  // namespace

// ---- passages ----------------------------------------------------------------------

std::optional<VerseRef> normalize(const BibleData &data, const VerseRef &ref)
{
    const int count = data.verse_count(ref.book, ref.chapter);
    if (!count || ref.verse < 1 || ref.verse > count) return std::nullopt;
    VerseRef r = ref;
    if (ref.end_verse == 0 || ref.end_verse <= ref.verse) {
        r.end_verse = 0;
        return r;
    }
    r.end_verse = (uint16_t)std::min<int>({ref.end_verse, count, ref.verse + kMaxRange - 1});
    return r;
}

std::optional<Passage> passage(const BibleData &data, const VerseRef &ref)
{
    const std::optional<VerseRef> r = normalize(data, ref);
    if (!r) return std::nullopt;
    Passage p;
    p.ref = *r;
    const int end = r->end_verse ? r->end_verse : r->verse;
    for (int v = r->verse; v <= end; v++) {
        if (v > r->verse) p.text += ' ';
        p.text.append(data.verse_text(data.verse_index(r->book, r->chapter, v)));
    }
    std::string span = std::to_string(r->chapter) + ":" + std::to_string(r->verse);
    if (end > r->verse) span += "-" + std::to_string(end);
    p.label = std::string(data.book_name(r->book)) + " " + span;
    p.short_label = std::string(data.book_short(r->book)) + " " + span;
    return p;
}

int find_book(std::string_view name, const BibleData &data)
{
    // name.toLowerCase().replace(/\./g, '').replace(/\s+/g, ' ').trim()
    std::string key;
    bool space = false;
    for (char c : name) {
        if (c == '.') continue;
        if (is_space(c)) {
            space = true;
            continue;
        }
        if (space && !key.empty()) key += ' ';
        space = false;
        key += lower(c);
    }
    auto lower_str = [](std::string_view v) {
        std::string out;
        for (char c : v) out += lower(c);
        return out;
    };
    // bookAliases() is a Map filled book by book, so a later book wins a
    // shared key: keep the last match.
    static const char *const kOrd[3][4] = {
        {"1", "1st", "first", "i"}, {"2", "2nd", "second", "ii"}, {"3", "3rd", "third", "iii"}};
    int found = -1;
    for (int b = 0; b < BibleData::kBooks; b++) {
        const std::string_view bname = data.book_name(b);
        const bool numbered = bname.size() > 2 && bname[0] >= '1' && bname[0] <= '3' && bname[1] == ' ';
        for (uint32_t i = 0; i < data.alias_count(b); i++) {
            const std::string_view alias = data.alias(b, i);
            if (numbered) {
                for (const char *ord : kOrd[bname[0] - '1']) {
                    if (key == std::string(ord) + " " + std::string(alias)) found = b;
                }
            } else if (key == alias) {
                found = b;
            }
        }
        if (key == lower_str(bname) || key == lower_str(data.book_short(b))) found = b;
    }
    return found;
}

std::optional<VerseRef> parse_ref(std::string_view text, const BibleData &data)
{
    // /^\s*(.+?)\s+(\d{1,3})\s*:\s*(\d{1,3})(?:\s*[-\u2013]\s*(\d{1,3}))?\s*$/
    // The tail is fixed-shape, so parse it from the end.
    size_t e = text.size();
    auto skip_space_back = [&](size_t &p) {
        while (p > 0 && is_space(text[p - 1])) p--;
    };
    auto digits_back = [&](size_t &p, int &value) {
        size_t start = p;
        while (start > 0 && text[start - 1] >= '0' && text[start - 1] <= '9') start--;
        const size_t n = p - start;
        if (n < 1 || n > 3) return false;
        value = 0;
        for (size_t i = start; i < p; i++) value = value * 10 + (text[i] - '0');
        p = start;
        return true;
    };
    skip_space_back(e);
    int last = 0;
    if (!digits_back(e, last)) return std::nullopt;
    int end_verse = 0, verse = last;
    // Optional "- N" / "\u2013 N" range.
    size_t p = e;
    skip_space_back(p);
    bool dash = false;
    if (p > 0 && text[p - 1] == '-') {
        p -= 1;
        dash = true;
    } else if (p >= 3 && text.substr(p - 3, 3) == "\xE2\x80\x93") {
        p -= 3;
        dash = true;
    }
    if (dash) {
        skip_space_back(p);
        if (!digits_back(p, verse)) return std::nullopt;
        end_verse = last;
        e = p;
    }
    skip_space_back(e);
    if (e == 0 || text[e - 1] != ':') return std::nullopt;
    e--;
    skip_space_back(e);
    int chapter = 0;
    if (!digits_back(e, chapter)) return std::nullopt;
    // \s+ before the chapter, then at least one character of book name.
    if (e == 0 || !is_space(text[e - 1])) return std::nullopt;
    skip_space_back(e);
    const int book = find_book(text.substr(0, e), data);
    if (book < 0) return std::nullopt;
    return VerseRef{(uint8_t)book, (uint16_t)chapter, (uint16_t)verse, (uint16_t)end_verse};
}

std::string ref_key(const VerseRef &ref)
{
    std::string k = std::to_string(ref.book) + ":" + std::to_string(ref.chapter) + ":" +
                    std::to_string(ref.verse);
    if (ref.end_verse) k += "-" + std::to_string(ref.end_verse);
    return k;
}

// ---- topics --------------------------------------------------------------------------

std::vector<TopicHit> match_topics(std::string_view input, const BibleData &data)
{
    // text.replace(/[’‘]/g, "'")
    std::string s;
    s.reserve(input.size());
    for (size_t i = 0; i < input.size(); i++) {
        if (i + 2 < input.size() && (uint8_t)input[i] == 0xE2 && (uint8_t)input[i + 1] == 0x80 &&
            ((uint8_t)input[i + 2] == 0x98 || (uint8_t)input[i + 2] == 0x99)) {
            s += '\'';
            i += 2;
        } else {
            s += input[i];
        }
    }

    // Per topic: /\b(?:t1|t2|...)s?\b/gi, scanned like matchAll.
    std::vector<TopicHit> out;
    for (uint32_t t = 0; t < data.topic_count(); t++) {
        const uint32_t n = data.topic(t).trigger_count;
        std::set<std::string> seen;
        size_t p = 0;
        while (p < s.size()) {
            size_t end = std::string::npos;
            if (boundary(s, p)) {
                for (uint32_t k = 0; k < n && end == std::string::npos; k++) {
                    const std::string_view trig = data.topic_trigger(t, k);
                    // Trigger, spaces matching \s+, case-insensitive.
                    size_t q = p;
                    bool ok = true;
                    for (char c : trig) {
                        if (c == ' ') {
                            const size_t q0 = q;
                            while (q < s.size() && is_space(s[q])) q++;
                            if (q == q0) { ok = false; break; }
                        } else {
                            if (q >= s.size() || lower(s[q]) != c) { ok = false; break; }
                            q++;
                        }
                    }
                    if (!ok) continue;
                    // s?\b — greedy, then without the s.
                    if (q < s.size() && lower(s[q]) == 's' && boundary(s, q + 1)) {
                        end = q + 1;
                    } else if (boundary(s, q)) {
                        end = q;
                    }
                }
            }
            if (end == std::string::npos || end == p) {
                p++;
                continue;
            }
            // m[0].toLowerCase().replace(/\s+/g, ' ')
            std::string key;
            bool in_ws = false;
            for (size_t i = p; i < end; i++) {
                if (is_space(s[i])) {
                    if (!in_ws) key += ' ';
                    in_ws = true;
                } else {
                    key += lower(s[i]);
                    in_ws = false;
                }
            }
            seen.insert(key);
            p = end;
        }
        if (!seen.empty()) out.push_back({t, (int)seen.size()});
    }
    std::stable_sort(out.begin(), out.end(), [](const TopicHit &a, const TopicHit &b) { return a.hits > b.hits; });
    return out;
}

// ---- search ----------------------------------------------------------------------------

std::vector<SearchHit> search(std::string_view text, const BibleData &data, size_t limit, int min_matched)
{
    constexpr double K1 = 1.2;
    constexpr double B = 0.75;
    // [...new Set(terms(text))]: unique, first-occurrence order.
    std::vector<std::string> query;
    for (std::string &t : terms(text, data)) {
        if (std::find(query.begin(), query.end(), t) == query.end()) query.push_back(std::move(t));
    }
    const double n = data.verse_count();
    const double avg = data.avg_len();

    // Map in insertion order, as JS Map iteration (ties keep that order).
    // A flat verse-indexed table rather than a hash map: one large block
    // (PSRAM on the device) instead of a small node per candidate verse, which
    // briefly ate ~36 KB of the internal RAM that Wi-Fi and TLS need.
    constexpr uint32_t kNone = UINT32_MAX;
    std::vector<uint32_t> slot(data.verse_count(), kNone);
    std::vector<SearchHit> acc;
    acc.reserve(1024);
    for (const std::string &term : query) {
        const Posting p = data.postings(term);
        if (!p.count) continue;
        // Skip terms so common they say nothing about the topic.
        if (p.count > n * 0.05) continue;
        const double idf = std::log(1 + (n - p.count + 0.5) / (p.count + 0.5));
        for (uint32_t i = 0; i < p.count; i++) {
            const uint32_t doc = p.docs[i];
            const double tf = p.tfs[i];
            const double norm = tf + K1 * (1 - B + (B * data.verse_len(doc)) / avg);
            const double sc = idf * ((tf * (K1 + 1)) / norm);
            if (doc >= slot.size()) continue;
            uint32_t &at = slot[doc];
            if (at == kNone) {
                at = (uint32_t)acc.size();
                acc.push_back({doc, sc, 1});
            } else {
                acc[at].score += sc;
                acc[at].matched++;
            }
        }
    }

    std::vector<SearchHit> hits;
    hits.reserve(acc.size());
    for (const SearchHit &h : acc) {
        if (h.matched < min_matched) continue;
        // Reward verses that touch more of the conversation, not one rare word.
        hits.push_back({h.verse, h.score * std::sqrt((double)h.matched), h.matched});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const SearchHit &a, const SearchHit &b) { return a.score > b.score; });
    if (hits.size() > limit) hits.resize(limit);
    return hits;
}

}  // namespace kjv
