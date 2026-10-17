import { measureTextWrap, getTextWidth } from '@evenrealities/pretext'
import { describe, expect, it } from 'vitest'
import { BODY, FOOTER, HEADER, SCREEN_H, fitLines, fitTail, innerWidth, maxLines, spread } from '../src/glasses/layout'
import { footer, suggestionBody, suggestionHeader, welcomeBody } from '../src/glasses/screens'
import type { Suggestion } from '../src/suggest/engine'
import { loadKjv } from './helpers'

const kjv = loadKjv()
const fits = (text: string, box: typeof BODY) =>
  measureTextWrap(text, innerWidth(box)).lineCount <= maxLines(box)

function suggestion(ref: { book: number; chapter: number; verse: number; endVerse?: number }, reason = 'Worry'): Suggestion {
  return { id: 1, passage: kjv.passage(ref)!, source: 'topic', reason, at: 0 }
}

describe('layout', () => {
  it('boxes stay on screen, in order, without overlap', () => {
    expect(HEADER.y + HEADER.h).toBeLessThanOrEqual(BODY.y)
    expect(BODY.y + BODY.h).toBeLessThanOrEqual(FOOTER.y)
    expect(FOOTER.y + FOOTER.h).toBeLessThanOrEqual(SCREEN_H)
    expect(maxLines(HEADER)).toBe(1)
    expect(maxLines(FOOTER)).toBe(1)
    expect(maxLines(BODY)).toBe(7)
  })

  it('fitLines leaves short text alone and trims long text at a word', () => {
    expect(fitLines('Jesus wept.', 500, 1)).toBe('Jesus wept.')
    const long = 'word '.repeat(200).trim()
    const fitted = fitLines(long, innerWidth(BODY), maxLines(BODY))
    expect(fitted.endsWith('…')).toBe(true)
    expect(fits(fitted, BODY)).toBe(true)
  })

  it('fitTail keeps the newest words', () => {
    const t = fitTail('one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen seventeen', 200)
    expect(t.startsWith('…')).toBe(true)
    expect(t.endsWith('seventeen')).toBe(true)
    expect(getTextWidth(t)).toBeLessThanOrEqual(200)
  })

  it('spread right-aligns within one line', () => {
    const s = spread('John 3:16', '2/5 ●', innerWidth(HEADER))
    expect(s.startsWith('John 3:16')).toBe(true)
    expect(s.endsWith('2/5 ●')).toBe(true)
    expect(getTextWidth(s)).toBeLessThanOrEqual(innerWidth(HEADER))
    expect(getTextWidth(s)).toBeGreaterThan(innerWidth(HEADER) - 20)
  })
})

describe('screens', () => {
  it('the longest verse in the Bible still fits the body', () => {
    // Esther 8:9 is the longest verse in the KJV.
    const s = suggestion({ book: 16, chapter: 8, verse: 9 })
    expect(s.passage.text.length).toBeGreaterThan(500)
    expect(fits(suggestionBody(s), BODY)).toBe(true)
  })

  it('John 3:16 shows in full', () => {
    const s = suggestion({ book: 42, chapter: 3, verse: 16 })
    expect(suggestionBody(s)).toBe(s.passage.text)
  })

  it('long headers truncate instead of wrapping', () => {
    const s = suggestion({ book: 50, chapter: 1, verse: 1 }, 'A deliberately very long reason from Claude here')
    const h = suggestionHeader(s, 12, 34, 'listening')
    expect(measureTextWrap(h, innerWidth(HEADER)).lineCount).toBe(1)
    expect(h.endsWith('12/34 ●')).toBe(true)
  })

  it('welcome and footer fit', () => {
    expect(fits(welcomeBody(), BODY)).toBe(true)
    const f = footer('so I told him that I just did not know what to do with all the stress at work and home')
    expect(measureTextWrap(f, innerWidth(FOOTER)).lineCount).toBe(1)
    expect(footer('', 'Paused · tap to resume')).toBe('Paused · tap to resume')
  })
})
