// Builds public/kjv.json from a public-domain KJV source.
//
//   node scripts/build-kjv.mjs                # downloads the source
//   node scripts/build-kjv.mjs path/to.json   # uses a local copy
//
// Source format (thiagobodruk/bible en_kjv.json): an array of 66 books in
// canonical order, each `{ abbrev, name, chapters: string[][] }`.
// Output format: `{ "books": string[][][] }` — books → chapters → verses, in
// the same canonical order as BOOKS in src/bible/books.ts.

import { readFile, writeFile, mkdir } from 'node:fs/promises'
import { dirname, join } from 'node:path'
import { fileURLToPath } from 'node:url'

const SOURCE_URL = 'https://raw.githubusercontent.com/thiagobodruk/bible/master/json/en_kjv.json'
const here = dirname(fileURLToPath(import.meta.url))
const outPath = join(here, '..', 'public', 'kjv.json')

async function loadSource(path) {
  if (path) return readFile(path, 'utf8')
  console.log(`Downloading ${SOURCE_URL}`)
  const res = await fetch(SOURCE_URL)
  if (!res.ok) throw new Error(`Download failed: HTTP ${res.status}`)
  return res.text()
}

// The G2 firmware font silently drops glyphs it doesn't have, so keep the
// text to plain ASCII and tidy the source's stray spacing.
function clean(verse) {
  return verse
    .replace(/[’‘]/g, "'")
    .replace(/[“”]/g, '"')
    .replace(/æ/g, 'ae')
    .replace(/Æ/g, 'Ae')
    .replace(/…/g, '...')
    .replace(/[—–]/g, '-')
    .replace(/\s+([,;:.?!])/g, '$1')
    .replace(/\s+/g, ' ')
    .trim()
}

const raw = (await loadSource(process.argv[2])).replace(/^﻿/, '')
const source = JSON.parse(raw)
if (!Array.isArray(source) || source.length !== 66) {
  throw new Error(`Expected 66 books, got ${source?.length}`)
}

const books = source.map(book => book.chapters.map(chapter => chapter.map(clean)))
const verseCount = books.flat(2).length
if (verseCount !== 31102) throw new Error(`Expected 31102 verses, got ${verseCount}`)

const nonAscii = books.flat(2).filter(v => /[^\x20-\x7e]/.test(v))
if (nonAscii.length) throw new Error(`Non-ASCII text remains, e.g. ${nonAscii[0]}`)

await mkdir(dirname(outPath), { recursive: true })
await writeFile(outPath, JSON.stringify({ books }))
console.log(`Wrote ${verseCount} verses to ${outPath}`)
