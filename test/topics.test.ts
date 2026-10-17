import { describe, expect, it } from 'vitest'
import { parseRef } from '../src/bible/kjv'
import { matchTopics, TOPICS } from '../src/bible/topics'
import { loadKjv } from './helpers'

describe('topics', () => {
  const kjv = loadKjv()

  it('every curated reference resolves to real verses, unclamped', () => {
    for (const topic of TOPICS) {
      for (const text of topic.refs) {
        const ref = parseRef(text)
        expect(ref, `${topic.id}: ${text} should parse`).not.toBeNull()
        const normalized = kjv.normalize(ref!)
        expect(normalized, `${topic.id}: ${text} should exist`).not.toBeNull()
        expect(normalized!.endVerse, `${topic.id}: ${text} range should not be clamped`).toBe(ref!.endVerse)
      }
    }
  })

  it('topic ids are unique', () => {
    expect(new Set(TOPICS.map(t => t.id)).size).toBe(TOPICS.length)
  })

  it('matches modern phrasing', () => {
    expect(matchTopics("I've been so stressed about the bills lately")[0].topic.id).toMatch(/anxiety|money/)
    expect(matchTopics("my dad passed away last week")[0].topic.id).toBe('grief')
    expect(matchTopics('I just feel burnt out at work').map(h => h.topic.id)).toContain('weary')
    expect(matchTopics("I can't sleep at night")[0].topic.id).toBe('peace')
  })

  it('needs whole words', () => {
    expect(matchTopics('the sadist').length).toBe(0)
    expect(matchTopics('a scarecrow').length).toBe(0)
  })
})
