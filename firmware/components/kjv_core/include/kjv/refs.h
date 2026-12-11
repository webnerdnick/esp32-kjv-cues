#pragma once

// Port of src/bible/refs.ts: Bible references spoken in conversation, e.g.
// "John 3:16", "John three sixteen", "first Corinthians 13 verses 4 through 7",
// "Psalm 23", "Romans chapter 8 verse 28".
//
// The TypeScript uses regular expressions; this is a hand-written matcher
// that tries alternatives in the same order the regex engine would (including
// backtracking over digit counts and optional groups), so results match. The
// golden tests in firmware/host_test check that.

#include <string>
#include <string_view>
#include <vector>

#include "kjv/bible_data.h"

namespace kjv {

// Replace spelled-out numbers (up to 199) with digits: "one hundred nineteen" -> "119".
std::string digitize_numbers(std::string_view text);

struct SpokenRef {
    VerseRef ref;   // end_verse 0 = single verse; chapter-only -> verse 1, end 3
    size_t index;   // offset in the digitized text
};

class RefFinder {
public:
    explicit RefFinder(const BibleData &data);
    std::vector<SpokenRef> find(std::string_view transcript) const;

private:
    struct Alias {
        std::string text;  // lowercase, single spaces
        int book;
    };
    std::vector<Alias> aliases_;  // longest first
    int psalms_ = -1;
};

}  // namespace kjv
