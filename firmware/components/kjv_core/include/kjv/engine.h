#pragma once

// Port of src/suggest/engine.ts (offline sources; Claude is a later phase).
// Turns committed transcript segments into verse suggestions:
//   1. mentioned - a reference spoken aloud ("turn to John 3:16"). Instant.
//   2. quoted    - a verse recited (nearly) word for word; beats topics.
//                  Reported as Source::Search with reason "Quoted".
//   3. topic     - curated modern-phrase -> verse table.
//   4. search    - BM25 over the whole KJV.

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "kjv/bible_data.h"
#include "kjv/match.h"
#include "kjv/refs.h"

namespace kjv {

enum class Source { Mentioned, Topic, Search };
const char *source_name(Source s);  // "mentioned" / "topic" / "search"

struct Suggestion {
    int id;
    Passage passage;
    Source source;
    std::string reason;
    int64_t at_ms;
};

class Engine {
public:
    explicit Engine(const BibleData &data);

    // Feed one committed segment at time now_ms; returns what to show (often
    // nothing). Suggestions are also appended to history().
    std::vector<Suggestion> add_final(const std::string &segment, int64_t now_ms);

    const std::deque<Suggestion> &history() const { return history_; }

    // Recent transcript, newest last, trimmed to roughly `chars`.
    std::string recent_transcript(size_t chars) const;

private:
    bool recently_shown(const VerseRef &ref, int64_t now, int64_t window) const;
    Suggestion make(Passage p, Source source, std::string reason, int64_t now);
    std::vector<Suggestion> from_mentions(const std::string &text, int64_t now);
    std::string search_window() const;
    std::optional<Suggestion> from_quote(int64_t now);
    std::optional<Suggestion> from_topics(const std::string &text, int64_t now);
    std::optional<Suggestion> from_search(int64_t now);
    void emit(const std::vector<Suggestion> &s, int64_t now);

    const BibleData &data_;
    RefFinder refs_;
    std::deque<std::string> segments_;
    std::deque<Suggestion> history_;
    std::map<std::string, int64_t> shown_at_;
    std::map<uint32_t, int64_t> topic_at_;
    int next_id_ = 1;
    int64_t last_local_at_;
    int words_since_search_ = 0;
};

}  // namespace kjv
