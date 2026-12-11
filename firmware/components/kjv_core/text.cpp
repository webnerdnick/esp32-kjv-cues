#include "kjv/text.h"

namespace kjv {

namespace {

bool is_lower(char c) { return c >= 'a' && c <= 'z'; }

// \w in JS regex: [A-Za-z0-9_]
bool is_word_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

bool ends_with(std::string_view s, std::string_view suffix)
{
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

}  // namespace

std::vector<std::string> tokenize(std::string_view text)
{
    // text.toLowerCase().replace(/'s\b/g, '').match(/[a-z]+/g)
    std::string s;
    s.reserve(text.size());
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] == '\'' && i + 1 < text.size() && lower(text[i + 1]) == 's' &&
            (i + 2 == text.size() || !is_word_char(text[i + 2]))) {
            i++;  // skip "'s"
            continue;
        }
        s += lower(text[i]);
    }
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (is_lower(c)) {
            cur += c;
        } else if (!cur.empty()) {
            out.push_back(std::move(cur));
            cur.clear();
        }
    }
    if (!cur.empty()) out.push_back(std::move(cur));
    return out;
}

std::string stem(std::string_view word, const BibleData &data)
{
    std::string w(word);
    for (uint32_t i = 0; i < data.suffix_count(); i++) {
        const std::string_view suffix = data.suffix(i);
        if (!ends_with(w, suffix) || w.size() - suffix.size() < 3) continue;
        // "bless" / "blesseth": don't peel the s off a double s.
        if (suffix == "s" && ends_with(w, "ss")) continue;
        w.resize(w.size() - suffix.size());
        break;
    }
    if (!w.empty() && w.back() == 'y') w.back() = 'i';
    if (w.size() > 3 && w.back() == 'e') w.pop_back();
    // "running" -> "runn" -> "run"
    if (w.size() > 3 && w[w.size() - 1] == w[w.size() - 2] && w.back() != 'l' && w.back() != 's') {
        w.pop_back();
    }
    return w;
}

std::vector<std::string> terms(std::string_view text, const BibleData &data)
{
    std::vector<std::string> out;
    for (const std::string &word : tokenize(text)) {
        if (word.size() < 3 || data.is_stopword(word)) continue;
        out.push_back(stem(word, data));
    }
    return out;
}

}  // namespace kjv
