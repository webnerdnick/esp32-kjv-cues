#include "kjv/bible_data.h"

#include <cstring>

namespace kjv {

namespace {

constexpr uint32_t kHeader = 32;
constexpr uint32_t kVersion = 1;

uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

}  // namespace

uint32_t crc32(const uint8_t *data, size_t size)
{
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; i++) c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

BibleData::Section BibleData::find(const char tag[4]) const
{
    for (uint32_t i = 0; i < section_count_; i++) {
        const uint8_t *e = data_ + kHeader + i * 12;
        if (memcmp(e, tag, 4) == 0) {
            return {data_ + rd32(e + 4), rd32(e + 8)};
        }
    }
    return {};
}

bool BibleData::open(const uint8_t *data, size_t size, std::string *error)
{
    auto fail = [&](const char *why) {
        if (error) *error = why;
        data_ = nullptr;
        return false;
    };
    if (!data || size < kHeader) return fail("file too small");
    if (memcmp(data, "KJVB", 4) != 0) return fail("bad magic (no Bible data flashed?)");
    if (rd32(data + 4) != kVersion) return fail("unsupported data version");
    const uint32_t file_size = rd32(data + 8);
    if (file_size > size || file_size < kHeader) return fail("truncated file");
    if (crc32(data + kHeader, file_size - kHeader) != rd32(data + 12)) return fail("CRC mismatch");

    data_ = data;
    size_ = file_size;
    section_count_ = rd32(data + 16);
    verse_count_ = rd32(data + 20);
    if (kHeader + (size_t)section_count_ * 12 > size_) return fail("bad section directory");
    for (uint32_t i = 0; i < section_count_; i++) {
        const uint8_t *e = data_ + kHeader + i * 12;
        if ((uint64_t)rd32(e + 4) + rd32(e + 8) > size_) return fail("section out of bounds");
    }

    book_ = find("BOOK");
    alia_ = find("ALIA");
    chap_ = find("CHAP");
    voff_ = find("VOFF");
    text_ = find("TEXT");
    vlen_ = find("VLEN");
    term_ = find("TERM");
    pdoc_ = find("PDOC");
    ptf_ = find("PTF\0");
    stop_ = find("STOP");
    sufx_ = find("SUFX");
    topc_ = find("TOPC");
    trig_ = find("TRIG");
    tref_ = find("TREF");
    strs_ = find("STRS");
    if (!book_.p || !chap_.p || !voff_.p || !text_.p || !vlen_.p || !term_.p || !pdoc_.p ||
        !ptf_.p || !stop_.p || !sufx_.p || !topc_.p || !trig_.p || !tref_.p || !strs_.p || !alia_.p) {
        return fail("missing section");
    }
    if (book_.size != kBooks * 20) return fail("bad BOOK section");
    chapter_total_ = chap_.size / 8;
    term_count_ = term_.size / 12;
    stop_count_ = stop_.size / 4;
    sufx_count_ = sufx_.size / 4;
    topic_count_ = topc_.size / 24;
    if (voff_.size != (verse_count_ + 1) * 4 || vlen_.size != verse_count_ * 2) {
        return fail("verse tables don't match verse count");
    }
    uint64_t total = 0;
    for (uint32_t i = 0; i < verse_count_; i++) total += u16(vlen_, i);
    avg_len_ = verse_count_ ? (double)total / verse_count_ : 0;
    return true;
}

std::string_view BibleData::str(uint32_t off) const
{
    if (off >= strs_.size) return {};
    const char *s = reinterpret_cast<const char *>(strs_.p + off);
    return std::string_view(s, strnlen(s, strs_.size - off));
}

uint32_t BibleData::u32(const Section &s, uint32_t index) const
{
    return rd32(s.p + index * 4);
}

uint16_t BibleData::u16(const Section &s, uint32_t index) const
{
    return rd16(s.p + index * 2);
}

// ---- books, chapters, verses ---------------------------------------------------

std::string_view BibleData::book_name(int book) const
{
    if (book < 0 || book >= kBooks) return {};
    return str(rd32(book_.p + book * 20 + 4));
}

std::string_view BibleData::book_short(int book) const
{
    if (book < 0 || book >= kBooks) return {};
    return str(rd32(book_.p + book * 20 + 8));
}

uint32_t BibleData::alias_count(int book) const
{
    if (book < 0 || book >= kBooks) return 0;
    return rd32(book_.p + book * 20 + 16);
}

std::string_view BibleData::alias(int book, uint32_t i) const
{
    if (i >= alias_count(book)) return {};
    return str(u32(alia_, rd32(book_.p + book * 20 + 12) + i));
}

uint32_t BibleData::chapter_base(int book) const
{
    return rd16(book_.p + book * 20);
}

int BibleData::chapter_count(int book) const
{
    if (book < 0 || book >= kBooks) return 0;
    return rd16(book_.p + book * 20 + 2);
}

int BibleData::verse_count(int book, int chapter) const
{
    if (chapter < 1 || chapter > chapter_count(book)) return 0;
    return (int)rd32(chap_.p + (chapter_base(book) + chapter - 1) * 8 + 4);
}

int32_t BibleData::verse_index(int book, int chapter, int verse) const
{
    if (verse < 1 || verse > verse_count(book, chapter)) return -1;
    return (int32_t)(rd32(chap_.p + (chapter_base(book) + chapter - 1) * 8) + verse - 1);
}

VerseRef BibleData::ref_of(uint32_t index) const
{
    VerseRef r;
    if (index >= verse_count_) return r;
    // Binary search the chapter table for the chapter containing index.
    uint32_t lo = 0, hi = chapter_total_;
    while (hi - lo > 1) {
        const uint32_t mid = (lo + hi) / 2;
        if (rd32(chap_.p + mid * 8) <= index) lo = mid; else hi = mid;
    }
    // Then the book containing that chapter.
    int b = 0;
    while (b + 1 < kBooks && chapter_base(b + 1) <= lo) b++;
    r.book = (uint8_t)b;
    r.chapter = (uint16_t)(lo - chapter_base(b) + 1);
    r.verse = (uint16_t)(index - rd32(chap_.p + lo * 8) + 1);
    return r;
}

std::string_view BibleData::verse_text(uint32_t index) const
{
    if (index >= verse_count_) return {};
    const uint32_t a = u32(voff_, index), b = u32(voff_, index + 1);
    return std::string_view(reinterpret_cast<const char *>(text_.p + a), b - a);
}

// ---- search index ---------------------------------------------------------------

uint16_t BibleData::verse_len(uint32_t index) const
{
    return index < verse_count_ ? u16(vlen_, index) : 0;
}

Posting BibleData::postings(std::string_view term) const
{
    uint32_t lo = 0, hi = term_count_;
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        const std::string_view t = str(rd32(term_.p + mid * 12));
        const int c = t.compare(term);
        if (c == 0) {
            const uint32_t first = rd32(term_.p + mid * 12 + 4);
            const uint32_t count = rd32(term_.p + mid * 12 + 8);
            return {reinterpret_cast<const uint16_t *>(pdoc_.p + first * 2), ptf_.p + first, count};
        }
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return {nullptr, nullptr, 0};
}

// ---- stemmer tables ---------------------------------------------------------------

bool BibleData::is_stopword(std::string_view word) const
{
    uint32_t lo = 0, hi = stop_count_;  // STOP is sorted
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        const int c = str(u32(stop_, mid)).compare(word);
        if (c == 0) return true;
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return false;
}

std::string_view BibleData::suffix(uint32_t i) const
{
    return i < sufx_count_ ? str(u32(sufx_, i)) : std::string_view{};
}

// ---- topics -------------------------------------------------------------------------

TopicView BibleData::topic(uint32_t i) const
{
    if (i >= topic_count_) return {};
    const uint8_t *t = topc_.p + i * 24;
    return {str(rd32(t)), str(rd32(t + 4)), rd32(t + 12), rd32(t + 20)};
}

std::string_view BibleData::topic_trigger(uint32_t topic, uint32_t i) const
{
    if (topic >= topic_count_) return {};
    const uint8_t *t = topc_.p + topic * 24;
    if (i >= rd32(t + 12)) return {};
    return str(u32(trig_, rd32(t + 8) + i));
}

VerseRef BibleData::topic_ref(uint32_t topic, uint32_t i) const
{
    VerseRef r;
    if (topic >= topic_count_) return r;
    const uint8_t *t = topc_.p + topic * 24;
    if (i >= rd32(t + 20)) return r;
    const uint8_t *e = tref_.p + (rd32(t + 16) + i) * 8;
    r.book = e[0];
    r.chapter = rd16(e + 2);
    r.verse = rd16(e + 4);
    r.end_verse = rd16(e + 6);
    return r;
}

}  // namespace kjv
