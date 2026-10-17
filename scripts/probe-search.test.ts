// Prints BM25 hits for sample conversation snippets, for tuning thresholds:
//   PROBE_OUT=probe.txt npx vitest run scripts/probe-search.test.ts
import { writeFileSync } from 'node:fs'
import { it } from 'vitest'
import { VerseIndex } from '../src/bible/search'
import { loadKjv } from '../test/helpers'

const SAMPLES = [
  "we were talking about how the shepherd goes after the one lost sheep and leaves the ninety and nine",
  "I keep thinking about the story where he fed five thousand people with five loaves and two fishes",
  "she said the house built on sand fell down when the storm and the rain came but the one on the rock stood",
  "so yeah the traffic was terrible this morning and then I spilled coffee on my shirt before the meeting",
  "my grandmother always said that a merry heart does good like a medicine and she laughed all the time",
  "the guy at the gym was telling me about his new protein shake and how many reps he does",
  "we planted seeds in the garden this spring and some fell on rocky ground and the birds ate the rest",
  "I think pride really does come before a fall, he was so arrogant and then he lost everything",
]

it('probe', () => {
  const kjv = loadKjv()
  const t0 = Date.now()
  const index = new VerseIndex(kjv)
  const lines = [`index build: ${Date.now() - t0} ms, ${index.size} verses`]
  for (const s of SAMPLES) {
    lines.push(`\n> ${s}`)
    for (const h of index.search(s, { limit: 3, minMatched: 3 })) {
      const p = kjv.passage(h.ref)!
      lines.push(`  ${h.score.toFixed(1)} m=${h.matched} ${p.label}: ${p.text.slice(0, 110)}`)
    }
  }
  writeFileSync(process.env.PROBE_OUT ?? 'probe.txt', lines.join('\n') + '\n')
})
