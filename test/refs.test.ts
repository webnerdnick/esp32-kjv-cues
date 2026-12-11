import { describe, expect, it } from 'vitest'
import { BOOKS, findBook } from '../src/bible/books'
import { parseRef } from '../src/bible/kjv'
import { digitizeNumbers, findSpokenRefs } from '../src/bible/refs'
import { loadKjv } from './helpers'

const label = (t: string) => {
  const kjv = loadKjv()
  return findSpokenRefs(t).map(r => kjv.passage(r.ref)?.label ?? 'INVALID')
}

describe('digitizeNumbers', () => {
  it.each([
    ['john three sixteen', 'john 3 16'],
    ['psalm one hundred nineteen', 'psalm 119'],
    ['psalm a hundred and three', 'psalm 103'],
    ['twenty-three', '23'],
    ['forty two', '42'],
    ['one hundred', '100'],
    ['a dog', 'a dog'],
  ])('%s → %s', (input, expected) => {
    expect(digitizeNumbers(input)).toBe(expected)
  })
})

describe('findSpokenRefs', () => {
  it.each([
    ['As it says in John 3:16, God loved the world', ['John 3:16']],
    ['john three sixteen', ['John 3:16']],
    ['Read First Corinthians 13 verses 4 through 7', ['1 Corinthians 13:4-7']],
    ['Romans chapter 8 verse 28', ['Romans 8:28']],
    ['Psalm 23 is my favorite', ['Psalms 23:1-3']],
    ['psalm 23 1', ['Psalms 23:1']],
    ['1 John 1:9 and John 1:1', ['1 John 1:9', 'John 1:1']],
    ['second timothy one seven', ['2 Timothy 1:7']],
    ['Philippians 4:6-7', ['Philippians 4:6-7']],
    ['Song of Solomon 2:4', ['Song of Solomon 2:4']],
  ])('%s', (input, expected) => {
    expect(label(input)).toEqual(expected)
  })

  it('allows a comma after the book, as speech-to-text writes pauses', () => {
    const refs = (t: string) => findSpokenRefs(t).map(r => r.ref)
    expect(refs('Romans, chapter six, verse four.')).toEqual([{ book: 44, chapter: 6, verse: 4, endVerse: undefined }])
    expect(refs('Romans, 6:4')).toEqual([{ book: 44, chapter: 6, verse: 4, endVerse: undefined }])
    expect(refs('I read a Psalm, 23 times')).toEqual([])
  })

  it('ignores ordinary uses of book names', () => {
    expect(label('I got a new job 2 weeks ago')).toEqual([])
    expect(label('Mark 3 times on the calendar')).toEqual([])
    expect(label('my friend James 5 years ago')).toEqual([])
    expect(label('the acts of kindness')).toEqual([])
  })

  it('rejects verses that do not exist', () => {
    const kjv = loadKjv()
    const [hit] = findSpokenRefs('John 3:99')
    expect(kjv.passage(hit.ref)).toBeNull()
  })
})

describe('book lookup', () => {
  it('resolves every canonical name and short form', () => {
    BOOKS.forEach((book, i) => {
      expect(findBook(book.name)).toBe(i)
      expect(findBook(book.short)).toBe(i)
    })
  })

  it.each([
    ['First John', 61],
    ['1st Corinthians', 45],
    ['Psalm', 18],
    ['Revelations', 65],
    ['1 Cor.', 45],
  ])('%s', (name, index) => {
    expect(findBook(name)).toBe(index)
  })

  it('parses written references', () => {
    expect(parseRef('1 John 1:9')).toEqual({ book: 61, chapter: 1, verse: 9 })
    expect(parseRef('Phil 4:6-7')).toEqual({ book: 49, chapter: 4, verse: 6, endVerse: 7 })
    expect(parseRef('Hezekiah 1:1')).toBeNull()
  })
})
