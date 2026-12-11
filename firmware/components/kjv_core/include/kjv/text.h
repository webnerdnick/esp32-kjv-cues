#pragma once

// Port of src/bible/text.ts: tokenizing and stemming shared by the verse
// index and the transcript side. The stopword and suffix lists come from
// kjv.bin, so they can't drift from the TypeScript originals.

#include <string>
#include <string_view>
#include <vector>

#include "kjv/bible_data.h"

namespace kjv {

// Lowercase ASCII words: "'s" possessives dropped, split on non-letters.
std::vector<std::string> tokenize(std::string_view text);

std::string stem(std::string_view word, const BibleData &data);

// Content-word stems, stopwords and words under 3 letters removed.
std::vector<std::string> terms(std::string_view text, const BibleData &data);

}  // namespace kjv
