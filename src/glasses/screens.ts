// What each container says, as pure functions of app state.

import type { Suggestion } from '../suggest/engine'
import { BODY, FOOTER, HEADER, fitLines, fitTail, innerWidth, maxLines, spread } from './layout'

export type MicState = 'listening' | 'paused' | 'off'

const MIC_ICON: Record<MicState, string> = { listening: '●', paused: '‖', off: '○' }

export interface Screen {
  header: string
  body: string
  footer: string
}

export function header(left: string, right: string): string {
  return spread(left, right, innerWidth(HEADER))
}

export function welcomeBody(): string {
  return fitLines(
    'Listening for scripture in the conversation.\n\nSwipe: browse verses\nTap: pause / resume\nDouble-tap: exit',
    innerWidth(BODY),
    maxLines(BODY),
  )
}

export function welcomeHeader(mic: MicState): string {
  return header('KJV Cues', MIC_ICON[mic])
}

export function suggestionHeader(s: Suggestion, position: number, total: number, mic: MicState): string {
  const right = `${position}/${total} ${MIC_ICON[mic]}`
  return header(`${s.passage.shortLabel} · ${s.reason}`, right)
}

export function suggestionBody(s: Suggestion): string {
  return fitLines(s.passage.text, innerWidth(BODY), maxLines(BODY))
}

/** Footer: the latest words heard, or a status line when there's no audio. */
export function footer(heard: string, status?: string): string {
  if (status) return fitTail(status, innerWidth(FOOTER))
  const text = heard.trim()
  return text ? fitTail(`› ${text}`, innerWidth(FOOTER)) : ' '
}
