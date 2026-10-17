import { BOOKS, findBook } from './books'

/** A verse or contiguous verse range within one chapter. */
export interface VerseRef {
  book: number // index into BOOKS
  chapter: number // 1-based
  verse: number // 1-based
  endVerse?: number // inclusive, same chapter
}

export interface Passage {
  ref: VerseRef
  label: string // "John 3:16" / "1 Corinthians 13:4-7"
  shortLabel: string // "John 3:16" / "1 Cor 13:4-7"
  text: string
}

/** Longest range we will show — keeps the glasses readable. */
export const MAX_RANGE = 6

export class Kjv {
  constructor(readonly books: string[][][]) {}

  static async load(url = `${import.meta.env.BASE_URL}kjv.json`): Promise<Kjv> {
    const res = await fetch(url)
    if (!res.ok) throw new Error(`Could not load KJV text (HTTP ${res.status})`)
    const data = (await res.json()) as { books: string[][][] }
    return new Kjv(data.books)
  }

  chapterCount(book: number): number {
    return this.books[book]?.length ?? 0
  }

  verseCount(book: number, chapter: number): number {
    return this.books[book]?.[chapter - 1]?.length ?? 0
  }

  verse(book: number, chapter: number, verse: number): string | null {
    return this.books[book]?.[chapter - 1]?.[verse - 1] ?? null
  }

  /**
   * Validate a reference against the text and clamp ranges. Returns null for
   * anything that doesn't exist — the guard that stops a hallucinated or
   * misheard reference from ever reaching the display.
   */
  normalize(ref: VerseRef): VerseRef | null {
    const count = this.verseCount(ref.book, ref.chapter)
    if (!count || ref.verse < 1 || ref.verse > count) return null
    if (ref.endVerse === undefined || ref.endVerse <= ref.verse) {
      return { book: ref.book, chapter: ref.chapter, verse: ref.verse }
    }
    const end = Math.min(ref.endVerse, count, ref.verse + MAX_RANGE - 1)
    return { ...ref, endVerse: end }
  }

  passage(ref: VerseRef): Passage | null {
    const r = this.normalize(ref)
    if (!r) return null
    const end = r.endVerse ?? r.verse
    const verses: string[] = []
    for (let v = r.verse; v <= end; v++) verses.push(this.verse(r.book, r.chapter, v)!)
    const span = end > r.verse ? `${r.verse}-${end}` : `${r.verse}`
    const book = BOOKS[r.book]
    return {
      ref: r,
      label: `${book.name} ${r.chapter}:${span}`,
      shortLabel: `${book.short} ${r.chapter}:${span}`,
      text: verses.join(' '),
    }
  }

  /** Iterate every verse; used to build the search index. */
  *allVerses(): Generator<{ book: number; chapter: number; verse: number; text: string }> {
    for (let b = 0; b < this.books.length; b++) {
      const chapters = this.books[b]
      for (let c = 0; c < chapters.length; c++) {
        const verses = chapters[c]
        for (let v = 0; v < verses.length; v++) {
          yield { book: b, chapter: c + 1, verse: v + 1, text: verses[v] }
        }
      }
    }
  }
}

/** Parse a written reference such as "Phil 4:6-7", "1 John 1:9" or "Psalm 23:1". */
export function parseRef(text: string): VerseRef | null {
  const m = /^\s*(.+?)\s+(\d{1,3})\s*:\s*(\d{1,3})(?:\s*[-–]\s*(\d{1,3}))?\s*$/.exec(text)
  if (!m) return null
  const book = findBook(m[1])
  if (book === null) return null
  return {
    book,
    chapter: Number(m[2]),
    verse: Number(m[3]),
    ...(m[4] ? { endVerse: Number(m[4]) } : {}),
  }
}

export function refKey(ref: VerseRef): string {
  return `${ref.book}:${ref.chapter}:${ref.verse}${ref.endVerse ? `-${ref.endVerse}` : ''}`
}
