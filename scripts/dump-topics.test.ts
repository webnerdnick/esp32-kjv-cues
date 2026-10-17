// Prints every curated topic verse for human review:
//   DUMP_OUT=topic-verses.txt npx vitest run scripts/dump-topics.test.ts
import { writeFileSync } from 'node:fs'
import { it } from 'vitest'
import { parseRef } from '../src/bible/kjv'
import { TOPICS } from '../src/bible/topics'
import { loadKjv } from '../test/helpers'

it('dump topic verses', () => {
  const kjv = loadKjv()
  const lines: string[] = []
  for (const t of TOPICS) {
    for (const r of t.refs) {
      const p = kjv.passage(parseRef(r)!)!
      lines.push(`[${t.id}] ${p.label}: ${p.text.slice(0, 140)}`)
    }
  }
  writeFileSync(process.env.DUMP_OUT ?? 'topic-verses.txt', lines.join('\n') + '\n')
})
