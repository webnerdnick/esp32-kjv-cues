#include "kjv/engine.h"

#include <algorithm>
#include <cctype>
#include <limits>

#include "kjv/text.h"

namespace kjv {

namespace {

constexpr int64_t kRepeatWindowMs = 15 * 60000;  // don't re-show a verse within this
constexpr int64_t kMentionRepeatMs = 2 * 60000;  // ...unless someone cites it again after this
constexpr int64_t kTopicCooldownMs = 3 * 60000;
constexpr int64_t kLocalGapMs = 20000;
constexpr int64_t kVerseFollowMs = 10000;  // "and verse 12" after "Amos chapter 6"
constexpr int kSearchMinNewWords = 25;
constexpr double kSearchMinScore = 25;
constexpr size_t kSearchWindowWords = 50;
// Quotes: see QUOTE_* in engine.ts.
constexpr double kQuoteStrongScore = 60;
constexpr int kQuoteStrongMatched = 5;
constexpr double kQuoteScore = 40;
constexpr int kQuoteMatched = 4;
constexpr double kQuoteLead = 1.6;
// Claude: see CLAUDE_* in engine.ts.
// A quote with no reference: the newest words repeat a run of consecutive
// words from one verse. Catches "For God so loved the world" and "The Lord
// is my shepherd", whose words are too common for the BM25 quote rules.
constexpr size_t kPhraseTailWords = 30;   // newest words checked
constexpr int kPhraseMinRun = 5;          // words in a row...
constexpr int kPhraseMinContent = 2;      // ...at least this many of them content words
constexpr int kPhraseShortRun = 4;        // or 4 in a row...
constexpr int kPhraseShortContent = 3;    // ...with 3 content words
constexpr int kPhraseLongRun = 7;         // or 7 in a row with any content word
constexpr uint32_t kPhraseMaxPostings = 2000;  // skip words in more verses than this as candidate sources
constexpr size_t kPhraseMaxCandidates = 6000;

constexpr int kClaudeMinNewWords = 15;
constexpr size_t kClaudeWindowChars = 1500;
constexpr int64_t kClaudeRetryMs = 2 * 60000;  // offline fallback lasts this long after an error
constexpr int64_t kClaudeIntervalMs = 20000;
constexpr int64_t kNever = std::numeric_limits<int64_t>::min() / 4;  // -Infinity

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; }

std::string trim(const std::string &s)
{
    size_t a = 0, b = s.size();
    while (a < b && is_space(s[a])) a++;
    while (b > a && is_space(s[b - 1])) b--;
    return s.substr(a, b - a);
}

// split(/\s+/)
std::vector<std::string> split_ws(const std::string &s)
{
    std::vector<std::string> out;
    std::string cur;
    size_t i = 0;
    while (i < s.size()) {
        if (is_space(s[i])) {
            out.push_back(cur);
            cur.clear();
            while (i < s.size() && is_space(s[i])) i++;
        } else {
            cur += s[i++];
        }
    }
    out.push_back(cur);
    return out;
}

int count_words(const std::string &s)
{
    int n = 0;
    bool in = false;
    for (char c : s) {
        if (!is_space(c) && !in) n++;
        in = !is_space(c);
    }
    return n;
}

}  // namespace

const char *source_name(Source s)
{
    switch (s) {
    case Source::Mentioned: return "mentioned";
    case Source::Claude: return "claude";
    case Source::Topic: return "topic";
    case Source::Search: return "search";
    }
    return "?";
}

Engine::Engine(const BibleData &data)
    : data_(data), refs_(data), last_local_at_(kNever), last_claude_at_(kNever), claude_failed_at_(kNever)
{
}

void Engine::set_claude(bool on)
{
    claude_ = on;
    claude_failed_at_ = kNever;
}

std::vector<Suggestion> Engine::claude_done(const std::vector<ClaudePick> &picks, int64_t now)
{
    claude_busy_ = false;
    std::vector<Suggestion> out;
    for (const ClaudePick &pick : picks) {
        // Drops anything that isn't a real KJV verse.
        const std::optional<VerseRef> ref = parse_ref(pick.reference, data_);
        std::optional<Passage> p = ref ? passage(data_, *ref) : std::nullopt;
        if (!p || recently_shown(p->ref, now, kRepeatWindowMs)) continue;
        out.push_back(make(std::move(*p), Source::Claude, pick.reason, now));
    }
    if (!out.empty()) emit(out, now);
    return out;
}

void Engine::claude_failed(int64_t now)
{
    claude_busy_ = false;
    claude_failed_at_ = now;  // fall back to offline matching rather than going silent
}

std::vector<Suggestion> Engine::add_final(const std::string &segment, int64_t now, std::optional<ClaudeAsk> *ask)
{
    if (ask) ask->reset();
    const std::string text = trim(segment);
    if (text.empty()) return {};
    segments_.push_back(text);
    if (segments_.size() > 200) {
        segments_.erase(segments_.begin(), segments_.begin() + 100);
        quoted_upto_ = quoted_upto_ > 100 ? quoted_upto_ - 100 : 0;
    }
    const int words = count_words(text);
    words_since_search_ += words;
    words_since_claude_ += words;

    std::vector<Suggestion> mentioned = from_mentions(text, now);
    if (!mentioned.empty()) {
        emit(mentioned, now);
        return mentioned;
    }

    // A recognisable quote is shown at once, with or without Claude.
    if (std::optional<Suggestion> quote = from_phrase(now)) {
        std::vector<Suggestion> out{*quote};
        emit(out, now);
        return out;
    }

    if (claude_ && now - claude_failed_at_ > kClaudeRetryMs) {
        // maybeAskClaude()
        if (claude_busy_ || words_since_claude_ < kClaudeMinNewWords || now - last_claude_at_ < kClaudeIntervalMs) {
            return {};
        }
        claude_busy_ = true;
        last_claude_at_ = now;
        words_since_claude_ = 0;
        if (ask) {
            ClaudeAsk a;
            a.transcript = recent_transcript(kClaudeWindowChars);
            const size_t from = history_.size() > 12 ? history_.size() - 12 : 0;
            for (size_t i = from; i < history_.size(); i++) a.shown.push_back(history_[i].passage.label);
            *ask = std::move(a);
        }
        return {};
    }

    // Someone repeating a quote already on screen: nothing new to guess at.
    if (repeat_quote_) return {};
    std::optional<Suggestion> local = from_quote(now);
    if (!local) local = from_topics(text, now);
    if (!local) local = from_search(now);
    if (!local) return {};
    std::vector<Suggestion> out{*local};
    emit(out, now);
    return out;
}

std::string Engine::recent_transcript(size_t chars) const
{
    std::string out;
    for (size_t i = segments_.size(); i-- > 0 && out.size() < chars;) {
        out = out.empty() ? segments_[i] : segments_[i] + " " + out;
    }
    if (out.size() <= chars) return out;
    out = out.substr(out.size() - chars);
    // .replace(/^\S*\s/, ''): drop the partial first word and one space.
    size_t i = 0;
    while (i < out.size() && !is_space(out[i])) i++;
    if (i < out.size()) out.erase(0, i + 1);
    return out;
}

bool Engine::recently_shown(const VerseRef &ref, int64_t now, int64_t window) const
{
    const auto it = shown_at_.find(ref_key(ref));
    return it != shown_at_.end() && now - it->second < window;
}

Suggestion Engine::make(Passage p, Source source, std::string reason, int64_t now)
{
    return Suggestion{next_id_++, std::move(p), source, std::move(reason), now};
}

std::vector<Suggestion> Engine::from_mentions(const std::string &text, int64_t now)
{
    std::vector<Suggestion> out;
    std::vector<SpokenRef> found = refs_.find(text);
    if (found.empty() && chapter_said_.chapter && now - chapter_said_at_ < kVerseFollowMs) {
        // "Amos chapter 6" then, as its own segment, "and verse 12".
        std::string rest = text;
        for (char &c : rest) c = (char)std::tolower((unsigned char)c);
        if (rest.rfind("and ", 0) == 0) rest.erase(0, 4);
        if (rest.rfind("verse", 0) == 0) {
            const std::string joined = std::string(data_.book_name(chapter_said_.book)) + " chapter " +
                                       std::to_string(chapter_said_.chapter) + " " + rest;
            for (SpokenRef &sr : refs_.find(joined)) {
                if (sr.index == 0 && !(sr.ref.verse == 1 && sr.ref.end_verse == 3)) {
                    found.push_back(sr);
                    break;
                }
            }
        }
    }
    chapter_said_ = {};
    for (const SpokenRef &sr : found) {
        if (sr.ref.verse == 1 && sr.ref.end_verse == 3) {
            chapter_said_ = sr.ref;
            chapter_said_at_ = now;
        }
        std::optional<Passage> p = passage(data_, sr.ref);
        if (!p || recently_shown(p->ref, now, kMentionRepeatMs)) continue;
        const std::string key = ref_key(p->ref);
        if (std::any_of(out.begin(), out.end(), [&](const Suggestion &s) { return ref_key(s.passage.ref) == key; })) {
            continue;
        }
        out.push_back(make(std::move(*p), Source::Mentioned, "Mentioned", now));
    }
    return out;
}

std::optional<Suggestion> Engine::from_topics(const std::string &text, int64_t now)
{
    if (now - last_local_at_ < kLocalGapMs / 2) return std::nullopt;
    for (const TopicHit &hit : match_topics(text, data_)) {
        const auto last = topic_at_.find(hit.topic);
        if (last != topic_at_.end() && now - last->second < kTopicCooldownMs) continue;
        const TopicView topic = data_.topic(hit.topic);
        for (uint32_t i = 0; i < topic.ref_count; i++) {
            std::optional<Passage> p = passage(data_, data_.topic_ref(hit.topic, i));
            if (!p || recently_shown(p->ref, now, kRepeatWindowMs)) continue;
            topic_at_[hit.topic] = now;
            last_local_at_ = now;
            return make(std::move(*p), Source::Topic, std::string(topic.label), now);
        }
    }
    return std::nullopt;
}

std::string Engine::search_window(size_t first_segment) const
{
    std::string recent;
    for (size_t i = segments_.size(); i-- > first_segment && recent.size() < 2000;) {
        recent = recent.empty() ? segments_[i] : segments_[i] + " " + recent;
    }
    const std::vector<std::string> words = split_ws(recent);
    std::string window;
    const size_t from = words.size() > kSearchWindowWords ? words.size() - kSearchWindowWords : 0;
    for (size_t i = from; i < words.size(); i++) {
        if (i > from) window += ' ';
        window += words[i];
    }
    return window;
}

std::optional<Suggestion> Engine::from_phrase(int64_t now)
{
    repeat_quote_ = false;
    // The newest words, as plain lowercase words (stopwords kept: they're
    // part of the phrase).
    std::vector<std::string> tail = tokenize(recent_transcript(400));
    if (tail.size() > kPhraseTailWords) tail.erase(tail.begin(), tail.end() - kPhraseTailWords);
    if ((int)tail.size() < kPhraseShortRun) return std::nullopt;
    std::vector<bool> content(tail.size());
    for (size_t i = 0; i < tail.size(); i++) {
        content[i] = tail[i].size() >= 3 && !data_.is_stopword(tail[i]);
    }

    // Candidates: verses holding any reasonably rare content word.
    // Rarest first, so the cap drops the least telling words.
    std::vector<std::string> stems;
    std::vector<Posting> lists;
    for (size_t i = 0; i < tail.size(); i++) {
        if (!content[i]) continue;
        std::string t = stem(tail[i], data_);
        if (std::find(stems.begin(), stems.end(), t) != stems.end()) continue;
        const Posting p = data_.postings(t);
        stems.push_back(std::move(t));
        if (p.count && p.count <= kPhraseMaxPostings) lists.push_back(p);
    }
    std::sort(lists.begin(), lists.end(), [](const Posting &a, const Posting &b) { return a.count < b.count; });
    std::vector<uint32_t> candidates;
    for (const Posting &p : lists) {
        if (candidates.size() + p.count > kPhraseMaxCandidates) break;
        candidates.insert(candidates.end(), p.docs, p.docs + p.count);
    }
    std::sort(candidates.begin(), candidates.end());
    candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());

    // Longest run of consecutive words shared with each candidate.
    struct Best {
        uint32_t verse = 0;
        int run = 0, content = 0;
    } best;
    bool tie = false;
    std::vector<int> prev, cur;
    for (uint32_t v : candidates) {
        const std::vector<std::string> words = tokenize(data_.verse_text(v));
        prev.assign(tail.size() + 1, 0);
        int run = 0, run_content = 0;
        for (const std::string &w : words) {
            cur.assign(tail.size() + 1, 0);
            for (size_t i = 0; i < tail.size(); i++) {
                if (tail[i] != w) continue;
                cur[i + 1] = prev[i] + 1;
                if (cur[i + 1] < run) continue;
                int c = 0;
                for (size_t k = i + 1 - cur[i + 1]; k <= i; k++) c += content[k];
                if (cur[i + 1] > run || c > run_content) {
                    run = cur[i + 1];
                    run_content = c;
                }
            }
            std::swap(prev, cur);
        }
        const bool enough = (run >= kPhraseMinRun && run_content >= kPhraseMinContent) ||
                            (run >= kPhraseShortRun && run_content >= kPhraseShortContent) ||
                            (run >= kPhraseLongRun && run_content >= 1);
        if (!enough) continue;
        if (recently_shown(data_.ref_of(v), now, kRepeatWindowMs)) {
            quoted_upto_ = segments_.size();  // a repeat: its words are accounted for too
            repeat_quote_ = true;
            continue;
        }
        if (run > best.run || (run == best.run && run_content > best.content)) {
            best = {v, run, run_content};
            tie = false;
        } else if (run == best.run && run_content == best.content) {
            tie = true;  // the same words in several verses: keep the first, unless it's short
        }
    }
    if (!best.run) return std::nullopt;
    // A phrase found in several verses needs to be long to be worth showing.
    if (tie && best.run < kPhraseMinRun + 2) return std::nullopt;
    std::optional<Passage> p = passage(data_, data_.ref_of(best.verse));
    if (!p) return std::nullopt;
    last_local_at_ = now;
    words_since_search_ = 0;
    quoted_upto_ = segments_.size();
    return make(std::move(*p), Source::Search, "Quoted", now);
}

std::optional<Suggestion> Engine::from_quote(int64_t now)
{
    if (now - last_local_at_ < kLocalGapMs / 2) return std::nullopt;
    // A verse just shown still sits in the window; judge what's left.
    std::vector<SearchHit> hits;
    for (const SearchHit &h : search(search_window(), data_, 6, 3)) {
        if (!recently_shown(data_.ref_of(h.verse), now, kRepeatWindowMs)) hits.push_back(h);
    }
    if (hits.empty()) return std::nullopt;
    const SearchHit &top = hits[0];
    const double next = hits.size() > 1 ? hits[1].score : 0;
    const bool strong = top.score >= kQuoteStrongScore && top.matched >= kQuoteStrongMatched;
    const bool leads = top.score >= kQuoteScore && top.matched >= kQuoteMatched && top.score >= kQuoteLead * next;
    if (!strong && !leads) return std::nullopt;
    std::optional<Passage> p = passage(data_, data_.ref_of(top.verse));
    if (!p) return std::nullopt;
    last_local_at_ = now;
    words_since_search_ = 0;
    return make(std::move(*p), Source::Search, "Quoted", now);
}

std::optional<Suggestion> Engine::from_search(int64_t now)
{
    if (words_since_search_ < kSearchMinNewWords || now - last_local_at_ < kLocalGapMs) return std::nullopt;
    words_since_search_ = 0;
    // Words a quote already accounted for would only find its neighbours.
    for (const SearchHit &hit : search(search_window(quoted_upto_), data_, 5, 3)) {
        if (hit.score < kSearchMinScore) break;
        const VerseRef ref = data_.ref_of(hit.verse);
        if (recently_shown(ref, now, kRepeatWindowMs)) continue;
        std::optional<Passage> p = passage(data_, ref);
        if (!p) continue;
        last_local_at_ = now;
        return make(std::move(*p), Source::Search, "Shared words", now);
    }
    return std::nullopt;
}

void Engine::emit(const std::vector<Suggestion> &suggestions, int64_t now)
{
    for (const Suggestion &s : suggestions) {
        shown_at_[ref_key(s.passage.ref)] = now;
        history_.push_back(s);
    }
    while (history_.size() > 100) history_.pop_front();
}

}  // namespace kjv
