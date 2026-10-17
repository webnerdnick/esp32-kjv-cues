// Pure text layout for the 576×288 display, measured with the firmware font
// metrics so nothing overflows (an overflowing text container scrolls
// internally and swallows the swipe gestures we use for browsing).

import { getTextWidth, measureTextWrap } from '@evenrealities/pretext'

export const SCREEN_W = 576
export const SCREEN_H = 288
export const LINE_H = 27

export interface Box {
  id: number
  name: string
  x: number
  y: number
  w: number
  h: number
  pad: number
}

// Header (reference + status) / verse body / one line of live transcript.
export const HEADER: Box = { id: 1, name: 'header', x: 0, y: 0, w: SCREEN_W, h: 33, pad: 3 }
export const BODY: Box = { id: 2, name: 'verse', x: 0, y: 36, w: SCREEN_W, h: 207, pad: 4 }
export const FOOTER: Box = { id: 3, name: 'heard', x: 0, y: 250, w: SCREEN_W, h: 35, pad: 4 }

export const innerWidth = (b: Box) => b.w - 2 * b.pad
export const maxLines = (b: Box) => Math.floor((b.h - 2 * b.pad) / LINE_H)

export const ELLIPSIS = '…'

/** Fit text into `lines` wrapped lines, cutting at a word and adding "…". */
export function fitLines(text: string, width: number, lines: number): string {
  if (measureTextWrap(text, width).lineCount <= lines) return text
  const words = text.split(' ')
  let lo = 0
  let hi = words.length
  while (lo < hi) {
    const mid = Math.ceil((lo + hi) / 2)
    const candidate = words.slice(0, mid).join(' ') + ELLIPSIS
    if (measureTextWrap(candidate, width).lineCount <= lines) lo = mid
    else hi = mid - 1
  }
  return words.slice(0, lo).join(' ').replace(/[,;:]$/, '') + ELLIPSIS
}

/** Keep the *end* of a string within one line, e.g. the latest words heard. */
export function fitTail(text: string, width: number): string {
  if (getTextWidth(text) <= width) return text
  const words = text.split(' ')
  let start = 0
  while (start < words.length - 1 && getTextWidth(ELLIPSIS + words.slice(start).join(' ')) > width) start++
  const tail = ELLIPSIS + words.slice(start).join(' ')
  if (getTextWidth(tail) <= width) return tail
  // A single giant word: trim characters from the front.
  let s = tail
  while (s.length > 1 && getTextWidth(ELLIPSIS + s) > width) s = s.slice(1)
  return ELLIPSIS + s
}

/** One line with `left` flush left and `right` pushed right using spaces. */
export function spread(left: string, right: string, width: number): string {
  const space = getTextWidth(' ')
  const rightW = getTextWidth(right)
  let l = left
  while (l.length > 1 && getTextWidth(l) + space + rightW > width) l = l.slice(0, -2) + ELLIPSIS
  const gap = Math.max(1, Math.floor((width - getTextWidth(l) - rightW) / space) - 1)
  return l + ' '.repeat(gap) + right
}
