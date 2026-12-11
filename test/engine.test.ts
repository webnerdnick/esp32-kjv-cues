import { beforeAll, describe, expect, it } from 'vitest'
import { VerseIndex } from '../src/bible/search'
import type { ClaudeSuggestion } from '../src/suggest/claude'
import { SuggestionEngine, type Suggestion } from '../src/suggest/engine'
import { loadKjv } from './helpers'

const kjv = loadKjv()
let index: VerseIndex
beforeAll(() => {
  index = new VerseIndex(kjv)
})

function setup(claude?: (t: string, shown: string[]) => Promise<ClaudeSuggestion[]>) {
  let clock = 1_000_000
  const out: Suggestion[] = []
  const errors: unknown[] = []
  const engine = new SuggestionEngine({
    kjv,
    index,
    claude: claude ? { suggest: claude } : null,
    claudeIntervalMs: 20_000,
    onSuggest: s => out.push(...s),
    onError: e => errors.push(e),
    now: () => clock,
  })
  return {
    engine,
    out,
    errors,
    labels: () => out.map(s => s.passage.label),
    advance: (ms: number) => {
      clock += ms
    },
  }
}

const flush = () => new Promise(r => setTimeout(r, 0))

describe('SuggestionEngine (local)', () => {
  it('surfaces spoken references immediately', () => {
    const t = setup()
    t.engine.addFinal('Like it says in Romans 8:28, all things work together')
    expect(t.labels()).toEqual(['Romans 8:28'])
    expect(t.out[0].source).toBe('mentioned')
  })

  it('maps modern feelings to curated verses', () => {
    const t = setup()
    t.engine.addFinal("Honestly I've been so anxious about everything lately")
    expect(t.labels()).toEqual(['Philippians 4:6-7'])
    expect(t.out[0].reason).toBe('Worry')
  })

  it('rotates through a topic instead of repeating', () => {
    const t = setup()
    t.engine.addFinal('I am so worried')
    t.advance(4 * 60_000)
    t.engine.addFinal('still worried about it')
    expect(t.labels()).toEqual(['Philippians 4:6-7', 'Matthew 6:34'])
  })

  it('respects the topic cooldown', () => {
    const t = setup()
    t.engine.addFinal('I am so worried')
    t.advance(30_000)
    t.engine.addFinal('really worried')
    expect(t.out).toHaveLength(1)
  })

  it('finds paraphrased scripture by full-text search', () => {
    const t = setup()
    t.engine.addFinal('remember the parable where the shepherd leaves the ninety and nine')
    t.engine.addFinal('and goes out into the wilderness looking for the one sheep that was lost')
    expect(t.labels()[0]).toBe('Luke 15:4')
    expect(t.out[0].source).toBe('search')
  })

  it('prefers a recited verse over a one-word topic match', () => {
    const t = setup()
    // "peace" alone would trigger the Peace topic (as heard live, with Soniox's slip).
    t.engine.addFinal('For I know the thoughts that I think toward you,')
    t.engine.addFinal('the thoughts of peace and of evil, not to give you an expected end.')
    expect(t.labels()).toEqual(['Jeremiah 29:11'])
    expect(t.out[0].source).toBe('search')
    expect(t.out[0].reason).toBe('Quoted')
  })

  it('recognises a short quote without waiting for more words', () => {
    const t = setup()
    t.engine.addFinal('the peace of God which passeth all understanding shall keep your hearts')
    expect(t.labels()).toEqual(['Philippians 4:7'])
    t.advance(15_000)
    t.engine.addFinal('trust in the Lord with all thine heart and lean not unto thine own understanding')
    expect(t.labels()).toEqual(['Philippians 4:7', 'Proverbs 3:5'])
  })

  it('stays quiet during small talk', () => {
    const t = setup()
    t.engine.addFinal('so yeah the traffic was terrible this morning and then I spilled coffee')
    t.engine.addFinal('on my shirt right before the meeting with the client from Denver, what a day')
    t.engine.addFinal('anyway did you watch the game last night, the second half was wild')
    expect(t.out).toEqual([])
  })
})

describe('SuggestionEngine (Claude)', () => {
  const long = 'my brother and I have not spoken in two years since the argument about the inheritance and I want to reach out'

  it('validates references and drops anything not in the KJV', async () => {
    const t = setup(async () => [
      { reference: 'Matthew 5:24', reason: 'Reconcile first' },
      { reference: 'Hezekiah 4:1', reason: 'Not a book' },
      { reference: 'John 3:99', reason: 'No such verse' },
    ])
    t.engine.addFinal(long)
    await flush()
    expect(t.labels()).toEqual(['Matthew 5:24'])
    expect(t.out[0].source).toBe('claude')
  })

  it('throttles calls and tells Claude what was already shown', async () => {
    const calls: string[][] = []
    const t = setup(async (_text, shown) => {
      calls.push(shown)
      return [{ reference: calls.length === 1 ? 'Romans 12:18' : 'Matthew 5:9', reason: 'Peace' }]
    })
    t.engine.addFinal(long)
    await flush()
    t.advance(5_000)
    t.engine.addFinal(long)
    await flush()
    expect(calls).toHaveLength(1)
    t.advance(20_000)
    t.engine.addFinal(long)
    await flush()
    expect(calls).toHaveLength(2)
    expect(calls[1]).toEqual(['Romans 12:18'])
  })

  it('still reacts to spoken references without waiting for Claude', () => {
    const t = setup(async () => [])
    t.engine.addFinal('turn with me to Psalm 23')
    expect(t.labels()).toEqual(['Psalms 23:1-3'])
  })

  it('falls back to local matching after an error, then retries Claude', async () => {
    let fail = true
    let calls = 0
    const t = setup(async () => {
      calls++
      if (fail) throw new Error('network down')
      return [{ reference: 'Psalms 133:1', reason: 'Brothers in unity' }]
    })
    t.engine.addFinal(long)
    await flush()
    expect(t.errors).toHaveLength(1)
    t.advance(30_000)
    t.engine.addFinal('I am honestly so scared about the surgery next week')
    expect(t.out.map(s => s.source)).toEqual(['topic'])
    fail = false
    t.advance(3 * 60_000)
    t.engine.addFinal(long)
    await flush()
    expect(calls).toBe(2)
    expect(t.out.at(-1)?.source).toBe('claude')
  })
})
