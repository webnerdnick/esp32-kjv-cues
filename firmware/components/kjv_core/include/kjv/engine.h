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

enum class Source { Mentioned, Claude, Topic, Search };
const char *source_name(Source s);  // "mentioned" / "claude" / "topic" / "search"

// Claude mode: the engine decides when to ask and what to keep; the caller
// makes the request (it's slow and needs the network) and reports back.
struct ClaudeAsk {
    std::string transcript;          // recent transcript, ~1500 chars
    std::vector<std::string> shown;  // labels already shown, oldest first
};
struct ClaudePick {
    std::string reference;  // as Claude wrote it, e.g. "Philippians 4:6-7"
    std::string reason;
};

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
    // nothing). Suggestions are also appended to history(). In Claude mode,
    // fills *ask when it's time to ask Claude; answer with claude_done() or
    // claude_failed(). Until then no other ask is made.
    std::vector<Suggestion> add_final(const std::string &segment, int64_t now_ms,
                                      std::optional<ClaudeAsk> *ask = nullptr);

    // Claude mode on/off. While on, Claude replaces topics and search, except
    // for a couple of minutes after a failed request.
    void set_claude(bool on);
    bool claude() const { return claude_; }
    std::vector<Suggestion> claude_done(const std::vector<ClaudePick> &picks, int64_t now_ms);
    void claude_failed(int64_t now_ms);

    const std::deque<Suggestion> &history() const { return history_; }

    // Recent transcript, newest last, trimmed to roughly `chars`.
    std::string recent_transcript(size_t chars) const;

private:
    bool recently_shown(const VerseRef &ref, int64_t now, int64_t window) const;
    Suggestion make(Passage p, Source source, std::string reason, int64_t now);
    std::vector<Suggestion> from_mentions(const std::string &text, int64_t now);
    // The newest words for BM25, from segment `first_segment` on.
    std::string search_window(size_t first_segment = 0) const;
    std::optional<Suggestion> from_phrase(int64_t now);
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
    // Last chapter-only mention ("Amos chapter 6"), for a verse said in the
    // next segment ("... and verse 12").
    VerseRef chapter_said_{};
    int64_t chapter_said_at_ = 0;
    int64_t last_local_at_;
    int words_since_search_ = 0;
    size_t quoted_upto_ = 0;
    bool repeat_quote_ = false;  // this segment repeats a quote shown recently  // segments_ index after the last phrase quote
    bool claude_ = false;
    bool claude_busy_ = false;
    int words_since_claude_ = 0;
    int64_t last_claude_at_;
    int64_t claude_failed_at_;
};

}  // namespace kjv
