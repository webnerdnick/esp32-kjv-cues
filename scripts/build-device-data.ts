// Builds firmware/data/kjv.bin: everything the ESP32 suggestion engine needs,
// generated from the same TypeScript modules the G2 app runs, so the device's
// search index uses identical tokenizing, stemming and stopwords.
//
//   npm run kjv          # once, fetches public/kjv.json
//   npm run device-data  # writes firmware/data/kjv.bin
//
// Format (little-endian; every section starts 4-byte aligned):
//
//   Header, 32 bytes
//     0  char[4] magic "KJVB"
//     4  u32     version (1)
//     8  u32     file size
//     12 u32     CRC-32 (IEEE, as zlib) of bytes [32, file size)
//     16 u32     section count
//     20 u32     verse count
//     24 f32     average verse length in index terms (BM25 avgdl)
//     28 u32     reserved (0)
//   Section directory: count × { char[4] tag, u32 offset, u32 size }
//
//   STRS  NUL-terminated strings; other sections refer to them by offset
//   BOOK  66 × { u16 first_chapter, u16 chapter_count, u32 name, u32 short,
//                u32 first_alias, u32 alias_count }                 (20 B)
//   ALIA  u32 string offsets (lowercase aliases, as in books.ts)
//   CHAP  chapters × { u32 first_verse, u32 verse_count }
//   VOFF  (verses + 1) × u32 offsets into TEXT (verse i = [off[i], off[i+1]))
//   TEXT  verse text, ASCII, no separators
//   VLEN  verses × u16, index terms per verse
//   TERM  terms × { u32 string, u32 first_posting, u32 doc_freq }, sorted by
//         string (byte order) for binary search                   (12 B)
//   PDOC  postings × u16 verse index (ascending within a term)
//   PTF   postings × u8 term frequency
//   STOP  u32 string offsets: stopwords
//   SUFX  u32 string offsets: stemmer suffixes, in the order tried
//   TOPC  topics × { u32 id, u32 label, u32 first_trigger, u32 trigger_count,
//                    u32 first_ref, u32 ref_count }                 (24 B)
//   TRIG  u32 string offsets: topic triggers
//   TREF  refs × { u8 book, u8 pad, u16 chapter, u16 verse, u16 end_verse }
//         (end_verse 0 = single verse), already validated and clamped

import { readFileSync, mkdirSync, writeFileSync } from 'node:fs'
import { crc32 } from 'node:zlib'
import { dirname, resolve } from 'node:path'
import { BOOKS } from '../src/bible/books'
import { Kjv, parseRef } from '../src/bible/kjv'
import { STOPWORDS, SUFFIXES, terms } from '../src/bible/text'
import { TOPICS } from '../src/bible/topics'

const OUT = resolve('firmware/data/kjv.bin')

const kjv = new Kjv((JSON.parse(readFileSync(resolve('public/kjv.json'), 'utf8')) as { books: string[][][] }).books)

// ---- strings ---------------------------------------------------------------

const strChunks: Buffer[] = []
const strIndex = new Map<string, number>()
let strSize = 0
function str(s: string): number {
  const hit = strIndex.get(s)
  if (hit !== undefined) return hit
  if (!/^[\x20-\x7e]*$/.test(s)) throw new Error(`non-ASCII string: ${JSON.stringify(s)}`)
  const off = strSize
  const b = Buffer.from(s + '\0', 'ascii')
  strChunks.push(b)
  strSize += b.length
  strIndex.set(s, off)
  return off
}

const u32s = (values: number[]) => {
  const b = Buffer.alloc(values.length * 4)
  values.forEach((v, i) => b.writeUInt32LE(v, i * 4))
  return b
}

// ---- books, chapters, verses -------------------------------------------------

if (BOOKS.length !== 66 || kjv.books.length !== 66) throw new Error('expected 66 books')

const book = Buffer.alloc(66 * 20)
const aliases: number[] = []
const chapters: number[] = []
const voff: number[] = []
const textChunks: Buffer[] = []
let textSize = 0
let verseCount = 0
let chapterCount = 0

for (let b = 0; b < 66; b++) {
  const meta = BOOKS[b]
  const chs = kjv.books[b]
  book.writeUInt16LE(chapterCount, b * 20)
  book.writeUInt16LE(chs.length, b * 20 + 2)
  book.writeUInt32LE(str(meta.name), b * 20 + 4)
  book.writeUInt32LE(str(meta.short), b * 20 + 8)
  book.writeUInt32LE(aliases.length, b * 20 + 12)
  book.writeUInt32LE(meta.aliases.length, b * 20 + 16)
  for (const a of meta.aliases) aliases.push(str(a))
  for (const verses of chs) {
    chapters.push(verseCount, verses.length)
    chapterCount++
    for (const text of verses) {
      if (!/^[\x20-\x7e]*$/.test(text)) throw new Error(`non-ASCII verse text at ${meta.name}`)
      voff.push(textSize)
      const t = Buffer.from(text, 'ascii')
      textChunks.push(t)
      textSize += t.length
      verseCount++
    }
  }
}
voff.push(textSize)
if (verseCount !== 31102) throw new Error(`expected 31102 verses, got ${verseCount}`)

// ---- BM25 index (mirrors VerseIndex in src/bible/search.ts) -------------------

const vlen = Buffer.alloc(verseCount * 2)
const postings = new Map<string, { docs: number[]; tfs: number[] }>()
let totalLen = 0
let doc = 0
for (const v of kjv.allVerses()) {
  const t = terms(v.text)
  vlen.writeUInt16LE(t.length, doc * 2)
  totalLen += t.length
  const counts = new Map<string, number>()
  for (const term of t) counts.set(term, (counts.get(term) ?? 0) + 1)
  for (const [term, tf] of counts) {
    let p = postings.get(term)
    if (!p) postings.set(term, (p = { docs: [], tfs: [] }))
    p.docs.push(doc)
    p.tfs.push(tf)
  }
  doc++
}
const avgLen = totalLen / verseCount

const sortedTerms = [...postings.keys()].sort((a, b) => Buffer.compare(Buffer.from(a), Buffer.from(b)))
const termTable = Buffer.alloc(sortedTerms.length * 12)
const totalPostings = sortedTerms.reduce((n, t) => n + postings.get(t)!.docs.length, 0)
const pdoc = Buffer.alloc(totalPostings * 2)
const ptf = Buffer.alloc(totalPostings)
// Term strings go in their own run of STRS so lookups stay cache-friendly.
let pi = 0
sortedTerms.forEach((term, i) => {
  const p = postings.get(term)!
  termTable.writeUInt32LE(str(term), i * 12)
  termTable.writeUInt32LE(pi, i * 12 + 4)
  termTable.writeUInt32LE(p.docs.length, i * 12 + 8)
  for (let k = 0; k < p.docs.length; k++) {
    if (p.tfs[k] > 255) throw new Error(`tf overflow for ${term}`)
    pdoc.writeUInt16LE(p.docs[k], pi * 2)
    ptf[pi] = p.tfs[k]
    pi++
  }
})

// ---- stemmer tables ---------------------------------------------------------

const stop = [...STOPWORDS].filter(Boolean).sort().map(str)
const sufx = SUFFIXES.map(str)

// ---- topics -----------------------------------------------------------------

const topc = Buffer.alloc(TOPICS.length * 24)
const trig: number[] = []
const trefs: Buffer[] = []
TOPICS.forEach((topic, i) => {
  topc.writeUInt32LE(str(topic.id), i * 24)
  topc.writeUInt32LE(str(topic.label), i * 24 + 4)
  topc.writeUInt32LE(trig.length, i * 24 + 8)
  topc.writeUInt32LE(topic.triggers.length, i * 24 + 12)
  topc.writeUInt32LE(trefs.length, i * 24 + 16)
  topc.writeUInt32LE(topic.refs.length, i * 24 + 20)
  for (const t of topic.triggers) trig.push(str(t))
  for (const r of topic.refs) {
    const parsed = parseRef(r)
    const ref = parsed && kjv.normalize(parsed)
    if (!ref) throw new Error(`topic ${topic.id}: bad ref ${r}`)
    const b = Buffer.alloc(8)
    b.writeUInt8(ref.book, 0)
    b.writeUInt16LE(ref.chapter, 2)
    b.writeUInt16LE(ref.verse, 4)
    b.writeUInt16LE(ref.endVerse ?? 0, 6)
    trefs.push(b)
  }
})

// ---- assemble ---------------------------------------------------------------

const sections: [string, Buffer][] = [
  ['BOOK', book],
  ['ALIA', u32s(aliases)],
  ['CHAP', u32s(chapters)],
  ['VOFF', u32s(voff)],
  ['TEXT', Buffer.concat(textChunks)],
  ['VLEN', vlen],
  ['TERM', termTable],
  ['PDOC', pdoc],
  ['PTF\0', ptf],
  ['STOP', u32s(stop)],
  ['SUFX', u32s(sufx)],
  ['TOPC', topc],
  ['TRIG', u32s(trig)],
  ['TREF', Buffer.concat(trefs)],
  ['STRS', Buffer.concat(strChunks)], // last: every section above adds strings
]

const HEADER = 32
const align4 = (n: number) => (n + 3) & ~3
let offset = align4(HEADER + sections.length * 12)
const dir = Buffer.alloc(sections.length * 12)
const layout = sections.map(([tag, data], i) => {
  const at = offset
  dir.write(tag, i * 12, 4, 'latin1')
  dir.writeUInt32LE(at, i * 12 + 4)
  dir.writeUInt32LE(data.length, i * 12 + 8)
  offset = align4(at + data.length)
  return { at, data }
})

const file = Buffer.alloc(offset)
file.write('KJVB', 0, 'latin1')
file.writeUInt32LE(1, 4)
file.writeUInt32LE(file.length, 8)
file.writeUInt32LE(sections.length, 16)
file.writeUInt32LE(verseCount, 20)
file.writeFloatLE(avgLen, 24)
dir.copy(file, HEADER)
for (const { at, data } of layout) data.copy(file, at)
file.writeUInt32LE(crc32(file.subarray(HEADER)), 12)

mkdirSync(dirname(OUT), { recursive: true })
writeFileSync(OUT, file)

const kb = (n: number) => `${(n / 1024).toFixed(0)} KB`
console.log(`wrote ${OUT}: ${kb(file.length)}`)
for (const [tag, data] of sections) console.log(`  ${tag.replace('\0', ' ')} ${kb(data.length).padStart(8)}`)
console.log(
  `  ${verseCount} verses, ${chapterCount} chapters, ${sortedTerms.length} terms, ` +
    `${totalPostings} postings, avg ${avgLen.toFixed(3)} terms/verse, ${TOPICS.length} topics`,
)
