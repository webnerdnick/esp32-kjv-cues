// Soniox real-time STT over a browser WebSocket.
//
// Browsers can't set an Authorization header on a WebSocket, so the key goes
// in the protocols list as ["soniox-api-key", key], per Soniox's docs. A bad
// key doesn't fail the handshake: the socket opens, then an error message
// arrives and the server closes it.
//
// Soniox streams tokens: final tokens arrive once (incrementally), non-final
// tokens are resent in each response as the current tail. Final tokens are
// buffered into a segment and handed to the engine at each endpoint or
// sentence end, so a reference like "John 3:16" isn't split mid-way.

import { BOOKS } from '../bible/books'
import type { SttCallbacks, SttClient } from './stt'

const ENDPOINT = 'wss://stt-rt.soniox.com/transcribe-websocket'
const KEEPALIVE_MS = 20_000 // server closes idle connections after 40 s
const MAX_BUFFERED_CHUNKS = 50 // ~5 s of audio while (re)connecting
const MAX_SEGMENT_WORDS = 30
// Errors a retry won't fix: bad/expired key, no credit, forbidden.
const FATAL_CODES = new Set([400, 401, 402, 403])

interface SonioxToken {
  text: string
  is_final?: boolean
}

interface SonioxResponse {
  tokens?: SonioxToken[]
  finished?: boolean
  error_code?: number
  error_type?: string
  error_message?: string
}

// Control tokens such as "<end>" (endpoint) and "<fin>" (finalize).
const isControl = (t: string) => /^<[a-z]+>$/.test(t.trim())

export function startSoniox(apiKey: string, cb: SttCallbacks): SttClient {
  const config = {
    model: 'stt-rt-v5',
    audio_format: 'pcm_s16le',
    sample_rate: 16000,
    num_channels: 1,
    language_hints: ['en'],
    enable_endpoint_detection: true,
    // Bias recognition toward Bible book names ("Habakkuk", "Philemon").
    context: {
      general: [{ key: 'topic', value: 'Conversation that may quote or discuss the King James Bible' }],
      terms: BOOKS.map(b => b.name),
    },
  }

  let ws: WebSocket | null = null
  let finalText = '' // everything committed this session
  let segment = '' // committed but not yet handed to the engine
  let pending: Uint8Array[] = []
  let closed = false
  let fatal = false
  let retries = 0
  let keepAlive: number | null = null

  function flushSegment(): string | undefined {
    const text = segment.replace(/\s+/g, ' ').trim()
    segment = ''
    return text || undefined
  }

  function connect() {
    cb.onStatus?.(retries ? 'reconnecting' : 'connecting')
    const socket = new WebSocket(ENDPOINT, ['soniox-api-key', apiKey])
    socket.binaryType = 'arraybuffer'
    ws = socket

    socket.onopen = () => {
      // The config must be the first message, before any audio.
      socket.send(JSON.stringify(config))
      cb.onStatus?.('open')
      for (const chunk of pending) socket.send(chunk)
      pending = []
    }

    socket.onmessage = event => {
      if (typeof event.data !== 'string') return
      let msg: SonioxResponse
      try {
        msg = JSON.parse(event.data)
      } catch {
        return
      }

      if (msg.error_code) {
        if (FATAL_CODES.has(msg.error_code)) fatal = true
        cb.onError?.(new Error(`Soniox error ${msg.error_code}: ${msg.error_message ?? msg.error_type ?? 'unknown'}`))
        return
      }
      // A healthy response means the key and config were accepted.
      retries = 0

      let interim = ''
      let endpoint = false
      for (const token of msg.tokens ?? []) {
        if (isControl(token.text)) {
          if (token.is_final) endpoint = true
          continue
        }
        if (token.is_final) {
          finalText += token.text
          segment += token.text
        } else {
          interim += token.text
        }
      }

      const words = (segment.match(/\S+/g) ?? []).length
      const sentenceEnd = /[.?!]["')\]]?\s*$/.test(segment) && !interim.trim()
      const newFinal = endpoint || sentenceEnd || words >= MAX_SEGMENT_WORDS || msg.finished ? flushSegment() : undefined

      cb.onSnapshot({ finalText: finalText.trim(), interimText: interim.trim(), newFinal })
    }

    socket.onerror = () => cb.onError?.(new Error('Soniox connection error — check the API key and network'))

    socket.onclose = event => {
      ws = null
      // Don't lose words that were committed right before the drop.
      const leftover = flushSegment()
      if (leftover) cb.onSnapshot({ finalText: finalText.trim(), interimText: '', newFinal: leftover })
      if (closed || fatal) {
        cb.onStatus?.('closed')
        return
      }
      if (retries >= 6) {
        cb.onError?.(new Error(`Soniox closed the stream (code ${event.code}${event.reason ? `: ${event.reason}` : ''})`))
        cb.onStatus?.('closed')
        return
      }
      // Sessions also end normally (e.g. max duration); just start a new one.
      retries++
      window.setTimeout(connect, Math.min(500 * 2 ** retries, 15000))
    }
  }

  function send(chunk: Uint8Array) {
    if (ws?.readyState === WebSocket.OPEN) {
      ws.send(chunk)
    } else {
      pending.push(chunk)
      if (pending.length > MAX_BUFFERED_CHUNKS) pending.shift()
    }
  }

  function stopKeepAlive() {
    if (keepAlive !== null) window.clearInterval(keepAlive)
    keepAlive = null
  }

  connect()

  return {
    sendPcm: send,
    pause() {
      stopKeepAlive()
      // Commit whatever is in flight so the last words before pausing count.
      if (ws?.readyState === WebSocket.OPEN) ws.send(JSON.stringify({ type: 'finalize' }))
      keepAlive = window.setInterval(() => {
        if (ws?.readyState === WebSocket.OPEN) ws.send(JSON.stringify({ type: 'keepalive' }))
      }, KEEPALIVE_MS)
    },
    resume() {
      stopKeepAlive()
      if (!ws && !closed) {
        retries = 0
        fatal = false
        connect()
      }
    },
    close() {
      closed = true
      stopKeepAlive()
      // An empty text frame ends the stream; an empty binary frame does not.
      if (ws?.readyState === WebSocket.OPEN) ws.send('')
      ws?.close()
    },
  }
}
