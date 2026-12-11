// Detects Bible references spoken in conversation, e.g.
//   "John 3:16", "John three sixteen", "first Corinthians 13 verses 4 through 7",
//   "Psalm 23", "Romans chapter 8 verse 28".
//
// Several book names are ordinary words or names (Job, Mark, Acts, James), so a
// match needs a strong signal: a colon, the word "chapter"/"verse", or two
// numbers in a row. A bare "<book> <n>" only counts for Psalms, which people
// routinely cite by chapter alone.

import { BOOKS } from './books'
import type { VerseRef } from './kjv'

// Null-prototype objects: a plain {} would treat "constructor" as a number word.
const UNITS: Record<string, number> = Object.assign(Object.create(null), {
  zero: 0, one: 1, two: 2, three: 3, four: 4, five: 5, six: 6, seven: 7, eight: 8, nine: 9,
  ten: 10, eleven: 11, twelve: 12, thirteen: 13, fourteen: 14, fifteen: 15, sixteen: 16,
  seventeen: 17, eighteen: 18, nineteen: 19,
})
const TENS: Record<string, number> = Object.assign(Object.create(null), {
  twenty: 20, thirty: 30, forty: 40, fifty: 50, sixty: 60, seventy: 70, eighty: 80, ninety: 90,
})

/** Replace spelled-out numbers (up to 199) with digits: "one hundred nineteen" → "119". */
export function digitizeNumbers(text: string): string {
  const words = text.split(/(\s+)/)
  const out: string[] = []
  let i = 0
  while (i < words.length) {
    const parsed = parseNumberAt(words, i)
    if (parsed) {
      out.push(String(parsed.value))
      i = parsed.next
    } else {
      out.push(words[i])
      i++
    }
  }
  return out.join('')
}

function wordAt(words: string[], i: number): string | null {
  const w = words[i]
  if (w === undefined || /^\s+$/.test(w)) return null
  return w.toLowerCase().replace(/[^a-z-]/g, '')
}

// `words` alternates token / whitespace, so the next token is at i + 2.
function parseNumberAt(words: string[], i: number): { value: number; next: number } | null {
  let w = wordAt(words, i)
  if (!w) return null
  let value = 0
  let next = i
  let matched = false

  if ((w === 'one' || w === 'a') && wordAt(words, i + 2) === 'hundred') {
    value = 100
    next = i + 4
    matched = true
    if (wordAt(words, next) === 'and') next += 2
    w = wordAt(words, next)
    if (!w) return { value, next: next - 1 }
  } else if (w === 'hundred') {
    return null
  }

  const hyphen = w ? /^([a-z]+)-([a-z]+)$/.exec(w) : null
  if (hyphen && TENS[hyphen[1]] !== undefined && UNITS[hyphen[2]] !== undefined && UNITS[hyphen[2]] < 10) {
    return { value: value + TENS[hyphen[1]] + UNITS[hyphen[2]], next: next + 1 }
  }
  if (w && TENS[w] !== undefined) {
    value += TENS[w]
    next += 2
    const unit = wordAt(words, next)
    if (unit && UNITS[unit] !== undefined && UNITS[unit] > 0 && UNITS[unit] < 10) {
      value += UNITS[unit]
      next += 2
    }
    return { value, next: next - 1 }
  }
  if (w && UNITS[w] !== undefined) {
    return { value: value + UNITS[w], next: next + 1 }
  }
  return matched ? { value, next: next - 1 } : null
}

// Spoken aliases only — abbreviations like "tim" or "phil" are names in speech.
function spokenAliases(): { alias: string; book: number }[] {
  const out: { alias: string; book: number }[] = []
  BOOKS.forEach((book, index) => {
    const numbered = /^([123]) /.exec(book.name)
    for (const alias of book.aliases) {
      if (alias.length <= 4 && alias !== book.name.toLowerCase() && !['job', 'mark', 'acts', 'ruth', 'joel', 'amos', 'luke', 'john', 'jude'].includes(alias)) continue
      if (numbered) {
        const n = numbered[1]
        const ords = n === '1' ? ['1', '1st', 'first'] : n === '2' ? ['2', '2nd', 'second'] : ['3', '3rd', 'third']
        for (const ord of ords) out.push({ alias: `${ord} ${alias}`, book: index })
      } else {
        out.push({ alias, book: index })
      }
    }
  })
  // Longest first so "1 john" wins over "john" and "song of solomon" over "song".
  return out.sort((a, b) => b.alias.length - a.alias.length)
}

const escape = (s: string) => s.replace(/[.*+?^${}()|[\]\\]/g, '\\$&').replace(/ /g, '\\s+')
const SPOKEN = spokenAliases()
const BOOK_BY_ALIAS = new Map(SPOKEN.map(s => [s.alias.replace(/\s+/g, ' '), s.book]))
const BOOK_PATTERN = SPOKEN.map(s => escape(s.alias)).join('|')
const RANGE = String.raw`(?:\s*(?:-|–|to|through|thru)\s*(\d{1,3}))?`

// Order matters: the most explicit form first.
const PATTERNS: { re: RegExp; kind: 'cv' | 'chapterWord' | 'twoNumbers' | 'chapterOnly' }[] = [
  // John 3:16, John 3:16-18, "Romans, 6:4" (speech-to-text often puts a comma after the book)
  { re: new RegExp(String.raw`\b(${BOOK_PATTERN}),?\s+(\d{1,3})\s*:\s*(\d{1,3})${RANGE}`, 'gi'), kind: 'cv' },
  // John 3 16 (speech-to-text without the colon)
  { re: new RegExp(String.raw`\b(${BOOK_PATTERN})\s+(\d{1,3})\s+(\d{1,3})${RANGE}\b`, 'gi'), kind: 'twoNumbers' },
  // Romans chapter 8 (verse 28) / Romans 8 verse 28 / verses 4 through 7 / Psalm 23 /
  // "Romans, chapter 6, verse 4" (a comma after the book only before "chapter":
  // "a Psalm, 23 times" isn't a reference)
  {
    re: new RegExp(
      String.raw`\b(${BOOK_PATTERN})(?:,?\s+chapter\s+|\s+)(\d{1,3})(?:,?\s+(?:verses?|v\.?)\s+(\d{1,3})${RANGE})?`,
      'gi',
    ),
    kind: 'chapterWord',
  },
]

export interface SpokenRef {
  ref: VerseRef
  /** Character offset in the input, for de-duplicating repeated mentions. */
  index: number
}

/**
 * Find references in a transcript. Chapter-only mentions resolve to verse 1
 * of that chapter (with a short range) so there is always something to show.
 */
export function findSpokenRefs(transcript: string): SpokenRef[] {
  const text = digitizeNumbers(transcript)
  const found: SpokenRef[] = []
  const taken: [number, number][] = []
  const overlaps = (s: number, e: number) => taken.some(([a, b]) => s < b && e > a)

  for (const { re, kind } of PATTERNS) {
    re.lastIndex = 0
    for (const m of text.matchAll(re)) {
      const start = m.index ?? 0
      const end = start + m[0].length
      if (overlaps(start, end)) continue
      const book = BOOK_BY_ALIAS.get(m[1].toLowerCase().replace(/\s+/g, ' '))
      if (book === undefined) continue
      const chapter = Number(m[2])
      const verse = m[3] ? Number(m[3]) : undefined
      const endVerse = m[4] ? Number(m[4]) : undefined

      if (kind === 'chapterWord') {
        const saidChapter = /chapter/i.test(m[0])
        const saidVerse = verse !== undefined
        const isPsalm = BOOKS[book].name === 'Psalms'
        if (!saidChapter && !saidVerse && !isPsalm) continue
      }
      if (chapter < 1) continue

      taken.push([start, end])
      found.push({
        index: start,
        ref: verse !== undefined
          ? { book, chapter, verse, endVerse }
          : { book, chapter, verse: 1, endVerse: 3 },
      })
    }
  }
  return found.sort((a, b) => a.index - b.index)
}
