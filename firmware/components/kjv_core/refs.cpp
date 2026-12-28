#include "kjv/refs.h"

#include <algorithm>
#include <cstring>
#include <optional>

namespace kjv {

namespace {

// ---- character classes (JS regex, no /u flag) ------------------------------

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_word(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || is_digit(c) || c == '_';
}
char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

// ---- number words ------------------------------------------------------------

struct NumWord {
    const char *word;
    int value;
};
constexpr NumWord kUnits[] = {
    {"zero", 0}, {"one", 1}, {"two", 2}, {"three", 3}, {"four", 4}, {"five", 5}, {"six", 6},
    {"seven", 7}, {"eight", 8}, {"nine", 9}, {"ten", 10}, {"eleven", 11}, {"twelve", 12},
    {"thirteen", 13}, {"fourteen", 14}, {"fifteen", 15}, {"sixteen", 16}, {"seventeen", 17},
    {"eighteen", 18}, {"nineteen", 19},
};
constexpr NumWord kTens[] = {
    {"twenty", 20}, {"thirty", 30}, {"forty", 40}, {"fifty", 50},
    {"sixty", 60}, {"seventy", 70}, {"eighty", 80}, {"ninety", 90},
};

int lookup(const NumWord *table, size_t n, std::string_view w)
{
    for (size_t i = 0; i < n; i++) {
        if (w == table[i].word) return table[i].value;
    }
    return -1;
}
int unit_of(std::string_view w) { return lookup(kUnits, sizeof(kUnits) / sizeof(*kUnits), w); }
int tens_of(std::string_view w) { return lookup(kTens, sizeof(kTens) / sizeof(*kTens), w); }

// text.split(/(\s+)/): alternating token / whitespace runs. A leading
// whitespace run yields an empty first token, as in JS.
std::vector<std::string_view> split_keep_ws(std::string_view text)
{
    std::vector<std::string_view> out;
    size_t i = 0;
    size_t start = 0;
    while (i < text.size()) {
        if (is_space(text[i])) {
            out.push_back(text.substr(start, i - start));
            const size_t ws = i;
            while (i < text.size() && is_space(text[i])) i++;
            out.push_back(text.substr(ws, i - ws));
            start = i;
        } else {
            i++;
        }
    }
    out.push_back(text.substr(start));
    return out;
}

// wordAt: null for missing or whitespace tokens; else lowercase with
// everything but [a-z-] removed. (An empty token gives "", which is falsy.)
std::optional<std::string> word_at(const std::vector<std::string_view> &words, size_t i)
{
    if (i >= words.size()) return std::nullopt;
    const std::string_view w = words[i];
    if (!w.empty() && std::all_of(w.begin(), w.end(), is_space)) return std::nullopt;
    std::string out;
    for (char c : w) {
        const char l = lower(c);
        if ((l >= 'a' && l <= 'z') || l == '-') out += l;
    }
    return out;
}

bool truthy(const std::optional<std::string> &w) { return w && !w->empty(); }

struct Parsed {
    int value;
    size_t next;
};

std::optional<Parsed> parse_number_at(const std::vector<std::string_view> &words, size_t i)
{
    std::optional<std::string> w = word_at(words, i);
    if (!truthy(w)) return std::nullopt;
    int value = 0;
    size_t next = i;
    bool matched = false;

    if ((*w == "one" || *w == "a") && word_at(words, i + 2) == std::optional<std::string>("hundred")) {
        value = 100;
        next = i + 4;
        matched = true;
        if (word_at(words, next) == std::optional<std::string>("and")) next += 2;
        w = word_at(words, next);
        if (!truthy(w)) return Parsed{value, next - 1};
    } else if (*w == "hundred") {
        return std::nullopt;
    }

    // "twenty-one"
    const size_t dash = w->find('-');
    if (dash != std::string::npos && dash > 0 && dash + 1 < w->size() &&
        w->find('-', dash + 1) == std::string::npos) {
        const std::string a = w->substr(0, dash), b = w->substr(dash + 1);
        const int t = tens_of(a), u = unit_of(b);
        if (t >= 0 && u >= 0 && u < 10) return Parsed{value + t + u, next + 1};
    }
    const int t = tens_of(*w);
    if (t >= 0) {
        value += t;
        next += 2;
        const std::optional<std::string> unit = word_at(words, next);
        if (truthy(unit)) {
            const int u = unit_of(*unit);
            if (u > 0 && u < 10) {
                value += u;
                next += 2;
            }
        }
        return Parsed{value, next - 1};
    }
    const int u = unit_of(*w);
    if (u >= 0) return Parsed{value + u, next + 1};
    if (matched) return Parsed{value, next - 1};
    return std::nullopt;
}

// ---- matcher primitives -------------------------------------------------------

// \s+ (greedy; never needs to give back, as nothing after it is whitespace)
size_t ws_plus(std::string_view s, size_t p)
{
    size_t q = p;
    while (q < s.size() && is_space(s[q])) q++;
    return q > p ? q : std::string::npos;
}
size_t ws_star(std::string_view s, size_t p)
{
    while (p < s.size() && is_space(s[p])) p++;
    return p;
}
// How many digits (0..3) start at p; \d{1,3} may then take any 1..n of them.
int digit_run(std::string_view s, size_t p)
{
    int n = 0;
    while (n < 3 && p + n < s.size() && is_digit(s[p + n])) n++;
    return n;
}
int to_int(std::string_view s, size_t p, int n)
{
    int v = 0;
    for (int i = 0; i < n; i++) v = v * 10 + (s[p + i] - '0');
    return v;
}
// Case-insensitive literal; returns end or npos.
size_t lit(std::string_view s, size_t p, std::string_view word)
{
    if (p + word.size() > s.size()) return std::string::npos;
    for (size_t i = 0; i < word.size(); i++) {
        if (lower(s[p + i]) != word[i]) return std::string::npos;
    }
    return p + word.size();
}
// Alias with spaces matching \s+ in the text.
size_t alias_at(std::string_view s, size_t p, std::string_view alias)
{
    for (size_t i = 0; i < alias.size(); i++) {
        if (alias[i] == ' ') {
            p = ws_plus(s, p);
            if (p == std::string::npos) return p;
        } else {
            if (p >= s.size() || lower(s[p]) != alias[i]) return std::string::npos;
            p++;
        }
    }
    return p;
}
bool boundary(std::string_view s, size_t p)
{
    const bool before = p > 0 && is_word(s[p - 1]);
    const bool after = p < s.size() && is_word(s[p]);
    return before != after;
}

// RANGE = (?:\s*(?:-|–|to|through|thru)\s*(\d{1,3}))?
// Calls k(end, end_verse) for each way it can match, in regex order (greedy
// first, then skipping the group). Returns true as soon as k does.
template <typename K>
bool range(std::string_view s, size_t p, K k)
{
    const size_t a = ws_star(s, p);
    static const char *const kSeps[] = {"-", "\xE2\x80\x93", "to", "through", "thru"};
    for (const char *sep : kSeps) {
        const size_t b = lit(s, a, sep);
        if (b == std::string::npos) continue;
        const size_t c = ws_star(s, b);
        for (int n = digit_run(s, c); n >= 1; n--) {
            if (k(c + n, to_int(s, c, n))) return true;
        }
    }
    return k(p, 0);
}

struct Match {
    size_t start, end;
    int book, chapter, verse, end_verse;  // verse -1 = not captured; end 0 = none
    bool said_chapter;
};

}  // namespace

std::string digitize_numbers(std::string_view text)
{
    const std::vector<std::string_view> words = split_keep_ws(text);
    std::string out;
    size_t i = 0;
    while (i < words.size()) {
        const std::optional<Parsed> parsed = parse_number_at(words, i);
        if (parsed) {
            out += std::to_string(parsed->value);
            i = parsed->next;
        } else {
            out.append(words[i]);
            i++;
        }
    }
    return out;
}

RefFinder::RefFinder(const BibleData &data)
{
    // spokenAliases(): abbreviations like "tim" or "phil" are names in speech.
    static const char *const kShortKeep[] = {"job", "mark", "acts", "ruth", "joel",
                                             "amos", "luke", "john", "jude"};
    for (int b = 0; b < BibleData::kBooks; b++) {
        const std::string_view name = data.book_name(b);
        std::string lname;
        for (char c : name) lname += lower(c);
        if (name == "Psalms") psalms_ = b;
        const bool numbered = name.size() > 2 && (name[0] == '1' || name[0] == '2' || name[0] == '3') &&
                              name[1] == ' ';
        for (uint32_t i = 0; i < data.alias_count(b); i++) {
            const std::string alias(data.alias(b, i));
            if (alias.size() <= 4 && alias != lname &&
                std::find_if(std::begin(kShortKeep), std::end(kShortKeep),
                             [&](const char *k) { return alias == k; }) == std::end(kShortKeep)) {
                continue;
            }
            if (numbered) {
                static const char *const kOrd[3][3] = {
                    {"1", "1st", "first"}, {"2", "2nd", "second"}, {"3", "3rd", "third"}};
                for (const char *ord : kOrd[name[0] - '1']) {
                    aliases_.push_back({std::string(ord) + " " + alias, b});
                }
            } else {
                aliases_.push_back({alias, b});
            }
        }
    }
    // Longest first (stable, like JS sort) so "1 john" wins over "john".
    std::stable_sort(aliases_.begin(), aliases_.end(),
                     [](const Alias &a, const Alias &b) { return a.text.size() > b.text.size(); });
}

std::vector<SpokenRef> RefFinder::find(std::string_view transcript) const
{
    const std::string digitized = digitize_numbers(transcript);
    const std::string_view s = digitized;
    std::vector<SpokenRef> found;
    std::vector<std::pair<size_t, size_t>> taken;
    auto overlaps = [&](size_t a, size_t b) {
        for (auto &t : taken) {
            if (a < t.second && b > t.first) return true;
        }
        return false;
    };

    // Try one pattern at position p. Returns the regex's first match there.
    enum Kind { CV, TWO_NUMBERS, CHAPTER_WORD };
    auto match_at = [&](Kind kind, size_t p) -> std::optional<Match> {
        if (p >= s.size() || !is_word(s[p]) || (p > 0 && is_word(s[p - 1]))) return std::nullopt;  // \b
        for (const Alias &alias : aliases_) {
            const size_t a = alias_at(s, p, alias.text);
            if (a == std::string::npos) continue;
            const size_t b = ws_plus(s, a);
            // CV and "chapter" allow a comma after the book: ,?\s+
            const size_t b_comma = (a < s.size() && s[a] == ',') ? ws_plus(s, a + 1) : b;
            Match m{p, 0, alias.book, 0, -1, 0, false};
            std::optional<Match> result;

            if (kind == CV) {
                // ,?\s+(\d{1,3})\s*:\s*(\d{1,3})RANGE
                const size_t b = b_comma;
                if (b == std::string::npos) continue;
                for (int nc = digit_run(s, b); nc >= 1 && !result; nc--) {
                    const size_t c = ws_star(s, b + nc);
                    if (c >= s.size() || s[c] != ':') continue;
                    const size_t d = ws_star(s, c + 1);
                    for (int nv = digit_run(s, d); nv >= 1 && !result; nv--) {
                        range(s, d + nv, [&](size_t end, int ev) {
                            m.chapter = to_int(s, b, nc);
                            m.verse = to_int(s, d, nv);
                            m.end_verse = ev;
                            m.end = end;
                            result = m;
                            return true;
                        });
                    }
                }
            } else if (kind == TWO_NUMBERS) {
                // \s+(\d{1,3})\s+(\d{1,3})RANGE\b
                if (b == std::string::npos) continue;
                for (int nc = digit_run(s, b); nc >= 1 && !result; nc--) {
                    const size_t c = ws_plus(s, b + nc);
                    if (c == std::string::npos) continue;
                    for (int nv = digit_run(s, c); nv >= 1 && !result; nv--) {
                        range(s, c + nv, [&](size_t end, int ev) {
                            if (!boundary(s, end)) return false;
                            m.chapter = to_int(s, b, nc);
                            m.verse = to_int(s, c, nv);
                            m.end_verse = ev;
                            m.end = end;
                            result = m;
                            return true;
                        });
                    }
                }
            } else {
                // (?:,?\s+chapter\s+|\s+)(\d{1,3})(?:,?\s+(?:verses?|v\.?)\s+(\d{1,3})RANGE)?
                // Nothing follows, so the first (greedy) way through succeeds.
                for (int with_chapter = 1; with_chapter >= 0 && !result; with_chapter--) {
                    size_t c = with_chapter ? b_comma : b;
                    if (c == std::string::npos) continue;
                    if (with_chapter) {
                        c = lit(s, c, "chapter");
                        if (c == std::string::npos) continue;
                        c = ws_plus(s, c);
                        if (c == std::string::npos) continue;
                    }
                    const int nc = digit_run(s, c);
                    if (nc == 0) continue;
                    m.chapter = to_int(s, c, nc);
                    m.said_chapter = with_chapter;
                    m.verse = -1;
                    m.end_verse = 0;
                    m.end = c + nc;
                    // Optional verse group, greedy.
                    const size_t g0 = c + nc;
                    bool got = false;
                    for (int comma = 1; comma >= 0 && !got; comma--) {
                        size_t g = g0;
                        if (comma) {
                            if (g >= s.size() || s[g] != ',') continue;
                            g++;
                        }
                        g = ws_plus(s, g);
                        if (g == std::string::npos) continue;
                        // Spoken "chapter 6 and verse 12": (?:and\s+)?
                        {
                            const size_t an = lit(s, g, "and");
                            const size_t g2 = an == std::string::npos ? an : ws_plus(s, an);
                            if (g2 != std::string::npos) g = g2;
                        }
                        // (?:verses?|v\.?)
                        std::vector<size_t> word_ends;
                        const size_t vs = lit(s, g, "verse");
                        if (vs != std::string::npos) {
                            if (vs < s.size() && lower(s[vs]) == 's') word_ends.push_back(vs + 1);
                            word_ends.push_back(vs);
                        }
                        const size_t v1 = lit(s, g, "v");
                        if (v1 != std::string::npos) {
                            if (v1 < s.size() && s[v1] == '.') word_ends.push_back(v1 + 1);
                            word_ends.push_back(v1);
                        }
                        for (size_t we : word_ends) {
                            const size_t h = ws_plus(s, we);
                            if (h == std::string::npos) continue;
                            const int nv = digit_run(s, h);
                            if (nv == 0) continue;
                            range(s, h + nv, [&](size_t end, int ev) {
                                m.verse = to_int(s, h, nv);
                                m.end_verse = ev;
                                m.end = end;
                                return true;
                            });
                            got = true;
                            break;
                        }
                    }
                    // "chapter" anywhere in the match text (it can only be the keyword).
                    result = m;
                }
            }
            if (result) return result;
        }
        return std::nullopt;
    };

    for (Kind kind : {CV, TWO_NUMBERS, CHAPTER_WORD}) {
        size_t p = 0;
        while (p < s.size()) {
            const std::optional<Match> m = match_at(kind, p);
            if (!m) {
                p++;
                continue;
            }
            p = m->end;  // matchAll continues after the match
            if (overlaps(m->start, m->end)) continue;
            if (kind == CHAPTER_WORD) {
                const bool said_verse = m->verse >= 0;
                if (!m->said_chapter && !said_verse && m->book != psalms_) continue;
            }
            if (m->chapter < 1) continue;
            taken.emplace_back(m->start, m->end);
            SpokenRef r;
            r.index = m->start;
            r.ref.book = (uint8_t)m->book;
            r.ref.chapter = (uint16_t)m->chapter;
            if (m->verse >= 0) {
                r.ref.verse = (uint16_t)m->verse;
                r.ref.end_verse = (uint16_t)m->end_verse;
            } else {
                r.ref.verse = 1;
                r.ref.end_verse = 3;
            }
            found.push_back(r);
        }
    }
    std::stable_sort(found.begin(), found.end(),
                     [](const SpokenRef &a, const SpokenRef &b) { return a.index < b.index; });
    return found;
}

}  // namespace kjv
