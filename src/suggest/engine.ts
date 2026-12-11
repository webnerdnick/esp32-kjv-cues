// Turns a stream of transcript segments into verse suggestions.
//
// Sources, in priority order:
//   1. mentioned — a reference spoken aloud ("turn to John 3:16"). Instant.
//   2. claude    — context-aware picks, throttled (Claude mode only).
//   3. quoted    — a verse recited (nearly) word for word: a BM25 hit strong
//                  enough to beat any topic. Reported as source "search".
//   4. topic     — curated modern-phrase → verse table. Instant, offline.
//   5. search    — BM25 over the whole KJV. Instant, offline.
// In Claude mode, topic/search only run as a fallback for a while after Claude errors.

import { parseRef, refKey, type Kjv, type Passage, type VerseRef } from '../bible/kjv'
import { findSpokenRefs } from '../bible/refs'
import type { VerseIndex } from '../bible/search'
import { matchTopics } from '../bible/topics'
import type { ClaudeSuggestion } from './claude'

export type SuggestionSource = 'mentioned' | 'claude' | 'topic' | 'search'

export interface Suggestion {
  id: number
  passage: Passage
  source: SuggestionSource
  reason: string
  at: number
}

export interface ClaudeLike {
  suggest(transcript: string, alreadyShown: string[]): Promise<ClaudeSuggestion[]>
}

export interface EngineOptions {
  kjv: Kjv
  index: VerseIndex
  claude?: ClaudeLike | null
  /** Minimum gap between Claude calls. */
  claudeIntervalMs?: number
  onSuggest(suggestions: Suggestion[]): void
  onError?(err: unknown): void
  now?: () => number
}

const REPEAT_WINDOW_MS = 15 * 60_000 // don't re-show a verse within this
const MENTION_REPEAT_MS = 2 * 60_000 // ...unless someone cites it again after this
const TOPIC_COOLDOWN_MS = 3 * 60_000
const LOCAL_GAP_MS = 20_000
const SEARCH_MIN_NEW_WORDS = 25
const SEARCH_MIN_SCORE = 25
const CLAUDE_MIN_NEW_WORDS = 15
const CLAUDE_WINDOW_CHARS = 1500
const CLAUDE_RETRY_MS = 2 * 60_000 // offline fallback lasts this long after an error
const SEARCH_WINDOW_WORDS = 50
// A quote: long recitations score ~80-140 with 6+ shared terms; loose
// conversational overlap stays under ~45 with 3-4. Short quotes lose their
// common words ("God", "Lord") to the df cut, so they also count when they
// clearly lead the next-best verse.
const QUOTE_STRONG_SCORE = 60
const QUOTE_STRONG_MATCHED = 5
const QUOTE_SCORE = 40
const QUOTE_MATCHED = 4
const QUOTE_LEAD = 1.6

const countWords = (s: string) => (s.match(/\S+/g) ?? []).length

export class SuggestionEngine {
  readonly history: Suggestion[] = []
  private segments: string[] = []
  private shownAt = new Map<string, number>()
  private topicAt = new Map<string, number>()
  private nextId = 1
  private lastLocalAt = -Infinity
  private wordsSinceSearch = 0
  private wordsSinceClaude = 0
  private lastClaudeAt = -Infinity
  private claudeBusy = false
  private claudeFailedAt = -Infinity
  private readonly now: () => number

  constructor(private opts: EngineOptions) {
    this.now = opts.now ?? (() => Date.now())
  }

  get claudeEnabled(): boolean {
    return !!this.opts.claude
  }

  setClaude(claude: ClaudeLike | null) {
    this.opts.claude = claude
    this.claudeFailedAt = -Infinity
  }

  /** Feed one committed transcript segment. */
  addFinal(segment: string): void {
    const text = segment.trim()
    if (!text) return
    this.segments.push(text)
    if (this.segments.length > 200) this.segments.splice(0, 100)
    const words = countWords(text)
    this.wordsSinceSearch += words
    this.wordsSinceClaude += words

    const mentioned = this.fromMentions(text)
    if (mentioned.length) {
      this.emit(mentioned)
      return
    }

    if (this.opts.claude && this.now() - this.claudeFailedAt > CLAUDE_RETRY_MS) {
      this.maybeAskClaude()
      return
    }

    const local = this.fromQuote() ?? this.fromTopics(text) ?? this.fromSearch()
    if (local) this.emit([local])
  }

  /** Recent transcript, newest last, trimmed to roughly `chars`. */
  recentTranscript(chars: number): string {
    let out = ''
    for (let i = this.segments.length - 1; i >= 0 && out.length < chars; i--) {
      out = out ? `${this.segments[i]} ${out}` : this.segments[i]
    }
    return out.length > chars ? out.slice(out.length - chars).replace(/^\S*\s/, '') : out
  }

  private recentlyShown(ref: VerseRef, windowMs = REPEAT_WINDOW_MS): boolean {
    const at = this.shownAt.get(refKey(ref))
    return at !== undefined && this.now() - at < windowMs
  }

  private make(passage: Passage, source: SuggestionSource, reason: string): Suggestion {
    return { id: this.nextId++, passage, source, reason, at: this.now() }
  }

  private fromMentions(text: string): Suggestion[] {
    const out: Suggestion[] = []
    for (const { ref } of findSpokenRefs(text)) {
      const passage = this.opts.kjv.passage(ref)
      if (!passage || this.recentlyShown(passage.ref, MENTION_REPEAT_MS)) continue
      if (out.some(s => refKey(s.passage.ref) === refKey(passage.ref))) continue
      out.push(this.make(passage, 'mentioned', 'Mentioned'))
    }
    return out
  }

  private fromTopics(text: string): Suggestion | null {
    const t = this.now()
    if (t - this.lastLocalAt < LOCAL_GAP_MS / 2) return null
    for (const { topic } of matchTopics(text)) {
      const last = this.topicAt.get(topic.id)
      if (last !== undefined && t - last < TOPIC_COOLDOWN_MS) continue
      for (const refText of topic.refs) {
        const passage = this.opts.kjv.passage(parseRef(refText)!)
        if (!passage || this.recentlyShown(passage.ref)) continue
        this.topicAt.set(topic.id, t)
        this.lastLocalAt = t
        return this.make(passage, 'topic', topic.label)
      }
    }
    return null
  }

  private searchWindow(): string {
    return this.recentTranscript(2000).split(/\s+/).slice(-SEARCH_WINDOW_WORDS).join(' ')
  }

  /** A recited verse wins over topics, and doesn't wait for SEARCH_MIN_NEW_WORDS. */
  private fromQuote(): Suggestion | null {
    const t = this.now()
    if (t - this.lastLocalAt < LOCAL_GAP_MS / 2) return null
    // A verse just shown still sits in the window; judge what's left.
    const hits = this.opts.index
      .search(this.searchWindow(), { limit: 6, minMatched: 3 })
      .filter(h => !this.recentlyShown(h.ref))
    const [top, next] = hits
    if (!top) return null
    const strong = top.score >= QUOTE_STRONG_SCORE && top.matched >= QUOTE_STRONG_MATCHED
    const leads = top.score >= QUOTE_SCORE && top.matched >= QUOTE_MATCHED && top.score >= QUOTE_LEAD * (next?.score ?? 0)
    if (!strong && !leads) return null
    const passage = this.opts.kjv.passage(top.ref)
    if (!passage) return null
    this.lastLocalAt = t
    this.wordsSinceSearch = 0
    return this.make(passage, 'search', 'Quoted')
  }

  private fromSearch(): Suggestion | null {
    const t = this.now()
    if (this.wordsSinceSearch < SEARCH_MIN_NEW_WORDS || t - this.lastLocalAt < LOCAL_GAP_MS) return null
    this.wordsSinceSearch = 0
    const window = this.searchWindow()
    for (const hit of this.opts.index.search(window, { limit: 5, minMatched: 3 })) {
      if (hit.score < SEARCH_MIN_SCORE) break
      if (this.recentlyShown(hit.ref)) continue
      const passage = this.opts.kjv.passage(hit.ref)
      if (!passage) continue
      this.lastLocalAt = t
      return this.make(passage, 'search', 'Shared words')
    }
    return null
  }

  private maybeAskClaude() {
    const t = this.now()
    const interval = this.opts.claudeIntervalMs ?? 20_000
    if (this.claudeBusy || this.wordsSinceClaude < CLAUDE_MIN_NEW_WORDS || t - this.lastClaudeAt < interval) return
    this.claudeBusy = true
    this.lastClaudeAt = t
    this.wordsSinceClaude = 0

    const shown = this.history.slice(-12).map(s => s.passage.label)
    this.opts.claude!
      .suggest(this.recentTranscript(CLAUDE_WINDOW_CHARS), shown)
      .then(results => {
        const out: Suggestion[] = []
        for (const r of results) {
          const ref = parseRef(r.reference)
          const passage = ref && this.opts.kjv.passage(ref)
          // Drops anything that isn't a real KJV verse.
          if (!passage || this.recentlyShown(passage.ref)) continue
          out.push(this.make(passage, 'claude', r.reason))
        }
        if (out.length) this.emit(out)
      })
      .catch(err => {
        // Fall back to offline matching rather than going silent.
        this.claudeFailedAt = this.now()
        this.opts.onError?.(err)
      })
      .finally(() => {
        this.claudeBusy = false
      })
  }

  private emit(suggestions: Suggestion[]) {
    const t = this.now()
    for (const s of suggestions) {
      this.shownAt.set(refKey(s.passage.ref), t)
      this.history.push(s)
    }
    if (this.history.length > 100) this.history.splice(0, this.history.length - 100)
    this.opts.onSuggest(suggestions)
  }
}
