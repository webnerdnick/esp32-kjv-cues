#pragma once

// Read-only view over kjv.bin (see scripts/build-device-data.ts for the
// format). Holds no copies: on the device the file is memory-mapped straight
// from flash; on the PC it's a file read into memory. Portable C++17, no ESP
// dependencies, so the engine can be tested on the host.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace kjv {

struct VerseRef {
    uint8_t book = 0;        // 0..65
    uint16_t chapter = 0;    // 1-based
    uint16_t verse = 0;      // 1-based
    uint16_t end_verse = 0;  // inclusive; 0 = single verse
};

struct Posting {
    const uint16_t *docs;  // verse indices, ascending (may be unaligned-safe: 2-byte aligned)
    const uint8_t *tfs;
    uint32_t count;
};

struct TopicView {
    std::string_view id;
    std::string_view label;
    uint32_t trigger_count;
    uint32_t ref_count;
};

class BibleData {
public:
    // Validates magic, version, size, CRC and section bounds. On failure
    // returns false and sets *error.
    bool open(const uint8_t *data, size_t size, std::string *error);

    uint32_t verse_count() const { return verse_count_; }
    // Exact mean of verse_len(), computed in double like the TypeScript.
    double avg_len() const { return avg_len_; }

    // Books / chapters / verses.
    static constexpr int kBooks = 66;
    std::string_view book_name(int book) const;
    std::string_view book_short(int book) const;
    uint32_t alias_count(int book) const;
    std::string_view alias(int book, uint32_t i) const;
    int chapter_count(int book) const;
    int verse_count(int book, int chapter) const;
    // Global verse index (0..verse_count-1), or -1 if the verse doesn't exist.
    int32_t verse_index(int book, int chapter, int verse) const;
    VerseRef ref_of(uint32_t index) const;
    std::string_view verse_text(uint32_t index) const;

    // Search index.
    uint16_t verse_len(uint32_t index) const;
    uint32_t term_count() const { return term_count_; }
    // Postings for a stemmed term; count == 0 if absent.
    Posting postings(std::string_view term) const;

    // Stemmer / tokenizer tables.
    bool is_stopword(std::string_view word) const;
    uint32_t suffix_count() const { return sufx_count_; }
    std::string_view suffix(uint32_t i) const;

    // Topics.
    uint32_t topic_count() const { return topic_count_; }
    TopicView topic(uint32_t i) const;
    std::string_view topic_trigger(uint32_t topic, uint32_t i) const;
    VerseRef topic_ref(uint32_t topic, uint32_t i) const;

private:
    struct Section {
        const uint8_t *p = nullptr;
        uint32_t size = 0;
    };
    Section find(const char tag[4]) const;
    std::string_view str(uint32_t off) const;
    uint32_t u32(const Section &s, uint32_t index) const;
    uint16_t u16(const Section &s, uint32_t index) const;
    uint32_t chapter_base(int book) const;  // global chapter index of chapter 1

    const uint8_t *data_ = nullptr;
    size_t size_ = 0;
    uint32_t section_count_ = 0;
    uint32_t verse_count_ = 0;
    double avg_len_ = 0;

    Section book_, alia_, chap_, voff_, text_, vlen_, term_, pdoc_, ptf_, stop_, sufx_, topc_,
        trig_, tref_, strs_;
    uint32_t chapter_total_ = 0, term_count_ = 0, stop_count_ = 0, sufx_count_ = 0,
             topic_count_ = 0;
};

// CRC-32 (IEEE, as zlib), used to validate the file.
uint32_t crc32(const uint8_t *data, size_t size);

}  // namespace kjv
