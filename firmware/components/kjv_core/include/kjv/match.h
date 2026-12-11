#pragma once

// Ports of src/bible/topics.ts (matchTopics), src/bible/search.ts (BM25) and
// Kjv.passage/normalize from src/bible/kjv.ts.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kjv/bible_data.h"

namespace kjv {

// ---- passages ------------------------------------------------------------------

constexpr int kMaxRange = 6;  // longest range we show

struct Passage {
    VerseRef ref;             // normalized; end_verse 0 = single verse
    std::string label;        // "John 3:16" / "1 Corinthians 13:4-7"
    std::string short_label;  // "John 3:16" / "1 Cor 13:4-7"
    std::string text;
};

// Validate and clamp. nullopt for anything that doesn't exist — the guard
// that stops a misheard reference from reaching the screen.
std::optional<VerseRef> normalize(const BibleData &data, const VerseRef &ref);
std::optional<Passage> passage(const BibleData &data, const VerseRef &ref);
// "book:chapter:verse[-end]", as refKey() in kjv.ts.
std::string ref_key(const VerseRef &ref);

// Written references, as parseRef()/findBook() in kjv.ts and books.ts:
// "Phil 4:6-7", "1 John 1:9", "First Corinthians 13:4". Not validated
// against the text; pass the result to passage().
int find_book(std::string_view name, const BibleData &data);  // -1 if unknown
std::optional<VerseRef> parse_ref(std::string_view text, const BibleData &data);

// ---- topics ----------------------------------------------------------------------

struct TopicHit {
    uint32_t topic;  // index into the data's topic table
    int hits;        // distinct triggers found
};

// Topics mentioned in text, strongest first (stable for ties).
std::vector<TopicHit> match_topics(std::string_view text, const BibleData &data);

// ---- search ------------------------------------------------------------------------

struct SearchHit {
    uint32_t verse;  // global verse index
    double score;
    int matched;     // distinct query terms present
};

std::vector<SearchHit> search(std::string_view text, const BibleData &data, size_t limit = 5,
                              int min_matched = 2);

}  // namespace kjv
