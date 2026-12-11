// Golden vectors for the C++ port, produced by the TypeScript implementation.
// The host test (firmware/host_test) checks the C++ reader/engine against
// these, so the two can't silently drift apart.
//
//   npm run device-data && npm run device-golden
//
// Tab-separated lines; the first field is the record type:
//   meta    verse_count  term_count  avg_len
//   verse   book  chapter  verse  index  text
//   len     index  term_count
//   term    stem  doc_freq  first_doc  first_tf  last_doc
//   stop    word  0|1
//   stem    word  stem
//   terms   text  space-separated terms
//   topic   index  id  label  trigger_count  first_trigger  book chapter verse end_verse

import { readFileSync, writeFileSync } from 'node:fs'
import { resolve } from 'node:path'
import { Kjv, parseRef } from '../src/bible/kjv'
import { STOPWORDS, stem, terms } from '../src/bible/text'
import { TOPICS } from '../src/bible/topics'

const OUT = resolve('firmware/data/golden.tsv')
const kjv = new Kjv((JSON.parse(readFileSync(resolve('public/kjv.json'), 'utf8')) as { books: string[][][] }).books)

const lines: string[] = []
const row = (...f: (string | number)[]) => {
  for (const x of f) if (String(x).includes('\t') || String(x).includes('\n')) throw new Error('tab/newline in field')
  lines.push(f.join('\t'))
}

// Index, exactly as build-device-data.ts / VerseIndex build it.
const verses = [...kjv.allVerses()]
const postings = new Map<string, { docs: number[]; tfs: number[] }>()
let total = 0
verses.forEach((v, doc) => {
  const t = terms(v.text)
  total += t.length
  const counts = new Map<string, number>()
  for (const term of t) counts.set(term, (counts.get(term) ?? 0) + 1)
  for (const [term, tf] of counts) {
    let p = postings.get(term)
    if (!p) postings.set(term, (p = { docs: [], tfs: [] }))
    p.docs.push(doc)
    p.tfs.push(tf)
  }
})
row('meta', verses.length, postings.size, (total / verses.length).toFixed(6))

// Deterministic sample: every 997th verse, plus well-known ones and the edges.
const picks = new Set<number>([0, verses.length - 1])
for (let i = 0; i < verses.length; i += 997) picks.add(i)
for (const r of ['John 3:16', 'Psalms 23:1', 'Phil 4:6', 'Gen 1:1', 'Rev 22:21', 'Ps 119:176', '3 John 1:14', 'Obad 1:21']) {
  const ref = parseRef(r)!
  picks.add(verses.findIndex(v => v.book === ref.book && v.chapter === ref.chapter && v.verse === ref.verse))
}
for (const i of [...picks].sort((a, b) => a - b)) {
  const v = verses[i]
  row('verse', v.book, v.chapter, v.verse, i, v.text)
  row('len', i, terms(v.text).length)
}

// Terms: a spread across the sorted vocabulary plus some meaningful ones.
const vocab = [...postings.keys()].sort()
const termPicks = new Set<string>()
for (let i = 0; i < vocab.length; i += 173) termPicks.add(vocab[i])
for (const w of ['love', 'shepherd', 'careful', 'anxious', 'forgive', 'jesus', 'righteous', 'bless', 'pray']) termPicks.add(stem(w))
for (const t of termPicks) {
  const p = postings.get(t)
  if (p) row('term', t, p.docs.length, p.docs[0], p.tfs[0], p.docs[p.docs.length - 1])
  else row('term', t, 0, -1, 0, -1)
}

for (const w of ['the', 'thou', 'love', 'behold', 'stressed', 'gonna', 'jesus', 'unto']) row('stop', w, STOPWORDS.has(w) ? 1 : 0)
for (const w of ['loveth', 'blesseth', 'running', 'mercy', 'careful', 'shepherds', 'forgiven', 'believedst', 'saved', 'bless', 'goes', 'spirit']) row('stem', w, stem(w))
for (const t of [
  "I'm so stressed about money and my job",
  'For God so loved the world, that he gave his only begotten Son',
  "The LORD is my shepherd; I shall not want.",
  'Blessed are they that mourn: for they shall be comforted.',
]) row('terms', t, terms(t).join(' '))

TOPICS.forEach((topic, i) => {
  const ref = kjv.normalize(parseRef(topic.refs[0])!)!
  row('topic', i, topic.id, topic.label, topic.triggers.length, topic.triggers[0], ref.book, ref.chapter, ref.verse, ref.endVerse ?? 0)
})

writeFileSync(OUT, lines.join('\n') + '\n')
console.log(`wrote ${OUT}: ${lines.length} records`)
