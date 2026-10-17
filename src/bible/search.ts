// BM25 full-text search over every KJV verse. Built in the WebView at startup
// (a few hundred ms), so the app works offline and with no API keys.

import type { Kjv, VerseRef } from './kjv'
import { terms } from './text'

const K1 = 1.2
const B = 0.75

export interface SearchHit {
  ref: VerseRef
  score: number
  matched: number // distinct query terms present in the verse
}

export class VerseIndex {
  private refs: VerseRef[] = []
  private lengths: Uint16Array
  private avgLength = 0
  private postings = new Map<string, { docs: number[]; tfs: number[] }>()

  constructor(kjv: Kjv) {
    const lengths: number[] = []
    for (const v of kjv.allVerses()) {
      const doc = this.refs.length
      this.refs.push({ book: v.book, chapter: v.chapter, verse: v.verse })
      const t = terms(v.text)
      lengths.push(t.length)
      const counts = new Map<string, number>()
      for (const term of t) counts.set(term, (counts.get(term) ?? 0) + 1)
      for (const [term, tf] of counts) {
        let p = this.postings.get(term)
        if (!p) this.postings.set(term, (p = { docs: [], tfs: [] }))
        p.docs.push(doc)
        p.tfs.push(tf)
      }
    }
    this.lengths = Uint16Array.from(lengths)
    this.avgLength = lengths.reduce((a, b) => a + b, 0) / lengths.length
  }

  get size(): number {
    return this.refs.length
  }

  /**
   * Score verses against free text. `minMatched` filters out verses that only
   * share a single word with the query — the main source of noise.
   */
  search(text: string, opts: { limit?: number; minMatched?: number } = {}): SearchHit[] {
    const { limit = 5, minMatched = 2 } = opts
    const queryTerms = [...new Set(terms(text))]
    const n = this.refs.length
    const scores = new Map<number, { score: number; matched: number }>()

    for (const term of queryTerms) {
      const p = this.postings.get(term)
      if (!p) continue
      // Skip terms so common they say nothing about the topic.
      if (p.docs.length > n * 0.05) continue
      const idf = Math.log(1 + (n - p.docs.length + 0.5) / (p.docs.length + 0.5))
      for (let i = 0; i < p.docs.length; i++) {
        const doc = p.docs[i]
        const tf = p.tfs[i]
        const norm = tf + K1 * (1 - B + (B * this.lengths[doc]) / this.avgLength)
        const s = idf * ((tf * (K1 + 1)) / norm)
        const cur = scores.get(doc)
        if (cur) {
          cur.score += s
          cur.matched++
        } else {
          scores.set(doc, { score: s, matched: 1 })
        }
      }
    }

    const hits: SearchHit[] = []
    for (const [doc, { score, matched }] of scores) {
      if (matched < minMatched) continue
      // Reward verses that touch more of the conversation, not one rare word.
      hits.push({ ref: this.refs[doc], score: score * Math.sqrt(matched), matched })
    }
    hits.sort((a, b) => b.score - a.score)
    return hits.slice(0, limit)
  }
}
