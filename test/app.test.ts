// @vitest-environment jsdom
//
// Runs the real src/main.ts against a fake Even bridge: verifies startup, what
// lands on each glasses container, gestures, the type-to-test box, and the
// mic → Soniox → suggestion path (with a fake WebSocket).

import { readFileSync } from 'node:fs'
import { resolve } from 'node:path'
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest'
import { OsEventTypeList, type EvenHubEvent } from '@evenrealities/even_hub_sdk'

// jsdom's import.meta.url isn't a file: URL; vitest runs from the project root.
const KJV_JSON = readFileSync(resolve('public/kjv.json'), 'utf8')

class FakeBridge {
  screen = new Map<number, string>()
  storage = new Map<string, string>()
  audio: { open: boolean; source?: string }[] = []
  shutdowns: number[] = []
  created = 0
  private listeners: ((e: EvenHubEvent) => void)[] = []

  async createStartUpPageContainer(c: { textObject: { containerID: number; content: string; isEventCapture: number }[] }) {
    this.created++
    expect(c.textObject.filter(t => t.isEventCapture === 1)).toHaveLength(1)
    for (const t of c.textObject) this.screen.set(t.containerID, t.content)
    return 0
  }
  async textContainerUpgrade(u: { containerID: number; content: string }) {
    this.screen.set(u.containerID, u.content)
    return true
  }
  async audioControl(open: boolean, source?: string) {
    this.audio.push({ open, source })
    return true
  }
  async shutDownPageContainer(mode: number) {
    this.shutdowns.push(mode)
    return true
  }
  async getLocalStorage(key: string) {
    return this.storage.get(key) ?? ''
  }
  async setLocalStorage(key: string, value: string) {
    this.storage.set(key, value)
    return true
  }
  onEvenHubEvent(cb: (e: EvenHubEvent) => void) {
    this.listeners.push(cb)
    return () => {
      this.listeners = this.listeners.filter(l => l !== cb)
    }
  }
  /** Plain objects stand in for the SDK's event classes. */
  emit(e: Record<string, unknown>) {
    for (const l of this.listeners) l(e as EvenHubEvent)
  }
  get header() { return this.screen.get(1) ?? '' }
  get body() { return this.screen.get(2) ?? '' }
  get footer() { return this.screen.get(3) ?? '' }
}

class FakeSocket {
  static last: FakeSocket | null = null
  static count = 0
  static OPEN = 1
  readyState = 0
  sent: unknown[] = []
  binaryType = ''
  onopen: (() => void) | null = null
  onmessage: ((e: { data: string }) => void) | null = null
  onerror: (() => void) | null = null
  onclose: ((e: { code: number; reason: string }) => void) | null = null
  constructor(public url: string, public protocols: string[]) {
    FakeSocket.last = this
    FakeSocket.count++
    queueMicrotask(() => {
      this.readyState = 1
      this.onopen?.()
    })
  }
  send(data: unknown) { this.sent.push(data) }
  close() {
    this.readyState = 3
  }
  /** Server-side close, as after an error. */
  drop(code = 1000) {
    this.readyState = 3
    this.onclose?.({ code, reason: '' })
  }
  message(msg: object) {
    this.onmessage?.({ data: JSON.stringify(msg) })
  }
  /** Soniox-style tokens: words carry their own leading spaces. */
  tokens(finals: string[], interim: string[] = []) {
    this.message({
      tokens: [...finals.map(text => ({ text, is_final: true })), ...interim.map(text => ({ text, is_final: false }))],
    })
  }
}

let bridge: FakeBridge

// performance.now() is monotonic; Date.now() can jump (WSL resyncs its clock).
async function waitFor(check: () => boolean, ms = 5000) {
  const start = performance.now()
  while (!check()) {
    if (performance.now() - start > ms) throw new Error('timed out waiting for condition')
    await new Promise(r => setTimeout(r, 20))
  }
}

async function boot(settings?: object) {
  bridge = new FakeBridge()
  if (settings) bridge.storage.set('kjvcues.settings', JSON.stringify(settings))
  vi.doMock('@evenrealities/even_hub_sdk', async importOriginal => ({
    ...(await importOriginal<object>()),
    waitForEvenAppBridge: async () => bridge,
  }))
  vi.stubGlobal('fetch', async () => new Response(KJV_JSON, { status: 200 }))
  vi.stubGlobal('WebSocket', FakeSocket)
  document.body.innerHTML = '<div id="app"></div>'
  await import('../src/main')
}

const tap = () => bridge.emit({ sysEvent: {} })
const swipe = (eventType: OsEventTypeList) => bridge.emit({ textEvent: { eventType } })

function typeLine(text: string) {
  const input = document.querySelector<HTMLInputElement>('#try-text')!
  input.value = text
  document.querySelector<HTMLFormElement>('#try')!.requestSubmit()
}

beforeEach(() => {
  vi.resetModules()
  FakeSocket.last = null
  FakeSocket.count = 0
})
afterEach(() => {
  vi.unstubAllGlobals()
  vi.doUnmock('@evenrealities/even_hub_sdk')
})

describe('app without keys (offline, type-to-test)', () => {
  it('starts, shows the welcome screen and asks for setup', async () => {
    await boot()
    expect(bridge.created).toBe(1)
    await waitFor(() => bridge.footer.includes('Soniox'))
    expect(bridge.header.startsWith('KJV Cues')).toBe(true)
    expect(bridge.body).toContain('Listening for scripture')
    expect(bridge.audio).toEqual([]) // no key → mic stays closed
    expect(document.querySelector('#status')!.textContent).toBe('Setup needed')
  })

  it('typed conversation produces suggestions on glasses and phone', async () => {
    await boot()
    typeLine("I've been really anxious about my mom's surgery")
    await waitFor(() => bridge.body.startsWith('Be careful for nothing'))
    // The body is sent first; the header follows one BLE write later.
    await waitFor(() => /^Phil 4:6-7 · Worry +1\/1 ○$/.test(bridge.header))
    expect(document.querySelector('#cur-ref')!.textContent).toBe('Philippians 4:6-7')

    typeLine('as Jesus said in John 14:27')
    await waitFor(() => /^John 14:27 · Mentioned +2\/2/.test(bridge.header))
    expect(bridge.body.startsWith('Peace I leave with you')).toBe(true)
  })

  it('swipes browse history and the newest is followed again at the end', async () => {
    await boot()
    typeLine('turn to Romans 8:28')
    typeLine('and Psalm 23')
    await waitFor(() => bridge.header.includes('2/2'))

    swipe(OsEventTypeList.SCROLL_TOP_EVENT)
    await waitFor(() => bridge.header.startsWith('Rom 8:28'))
    expect(bridge.header).toContain('1/2')

    // New suggestions don't yank the wearer away from what they're reading.
    typeLine('Genesis 1:1')
    await waitFor(() => bridge.header.includes('1/3'))
    expect(bridge.body.startsWith('And we know that all things')).toBe(true)

    swipe(OsEventTypeList.SCROLL_BOTTOM_EVENT)
    swipe(OsEventTypeList.SCROLL_BOTTOM_EVENT)
    await waitFor(() => bridge.header.includes('3/3'))
    expect(bridge.body).toBe('In the beginning God created the heaven and the earth.')
  })

  it('double-tap asks the system to exit; audio frames are not taps', async () => {
    await boot()
    bridge.emit({ audioEvent: { audioPcm: new Uint8Array(320), source: 'glasses' } })
    expect(bridge.shutdowns).toEqual([])
    bridge.emit({ sysEvent: { eventType: OsEventTypeList.DOUBLE_CLICK_EVENT } })
    expect(bridge.shutdowns).toEqual([1])
  })
})

describe('app with a Soniox key', () => {
  it('streams mic audio to Soniox and reacts to the transcript', async () => {
    await boot({ sonioxKey: 'snx-test', useClaude: false })
    await waitFor(() => FakeSocket.last?.readyState === 1)
    const ws = FakeSocket.last!
    expect(ws.url).toBe('wss://stt-rt.soniox.com/transcribe-websocket')
    expect(ws.protocols).toEqual(['soniox-api-key', 'snx-test'])

    // The first message is the config; the key is not in it.
    const config = JSON.parse(ws.sent[0] as string)
    expect(config).toMatchObject({ model: 'stt-rt-v5', audio_format: 'pcm_s16le', sample_rate: 16000, num_channels: 1 })
    expect(config.api_key).toBeUndefined()
    expect(config.context.terms).toContain('Habakkuk')
    expect(bridge.audio).toEqual([{ open: true, source: 'glasses' }])

    const pcm = new Uint8Array(3200)
    bridge.emit({ audioEvent: { audioPcm: pcm, source: 'glasses' } })
    expect(ws.sent).toContain(pcm)

    ws.tokens([], ['so', ' I', ' was', ' telling', ' her'])
    await waitFor(() => bridge.footer.includes('so I was telling her'))

    // Final tokens trickle in; the segment is handed over at the endpoint.
    ws.tokens(["I've", ' been', ' so', ' tired'])
    ws.tokens([' and', ' burnt', ' out', ' lately', '<end>'])
    await waitFor(() => bridge.header.includes('Weariness'))
    expect(bridge.body.startsWith('But they that wait upon the LORD')).toBe(true)
    expect(document.querySelector('#heard-final')!.textContent).toBe("I've been so tired and burnt out lately")
  })

  it('keeps a spoken reference together across token messages', async () => {
    await boot({ sonioxKey: 'snx-test', useClaude: false })
    await waitFor(() => FakeSocket.last?.readyState === 1)
    const ws = FakeSocket.last!
    ws.tokens(['As', ' it', ' says', ' in', ' John'])
    ws.tokens([' 3', ':', '16', ','], [' God'])
    ws.tokens([' God', ' so', ' loved', ' the', ' world', '.'])
    await waitFor(() => bridge.header.startsWith('John 3:16'))
  })

  it('reports a bad key once instead of reconnecting forever', async () => {
    await boot({ sonioxKey: 'wrong', useClaude: false })
    await waitFor(() => FakeSocket.last?.readyState === 1)
    FakeSocket.last!.message({ error_code: 401, error_type: 'unauthenticated', error_message: 'Invalid API key.' })
    FakeSocket.last!.drop(1008)
    await waitFor(() => document.querySelector('#notice')!.textContent!.includes('Invalid API key'))
    await new Promise(r => setTimeout(r, 1200))
    expect(FakeSocket.count).toBe(1)
  })

  it('reconnects after a dropped session', async () => {
    await boot({ sonioxKey: 'snx-test', useClaude: false })
    await waitFor(() => FakeSocket.last?.readyState === 1)
    const first = FakeSocket.last!
    first.drop(1006)
    await waitFor(() => FakeSocket.count === 2 && FakeSocket.last!.readyState === 1)
    expect(JSON.parse(FakeSocket.last!.sent[0] as string).model).toBe('stt-rt-v5')
  })

  it('tap pauses (finalizing and keeping the stream alive) and resumes', async () => {
    await boot({ sonioxKey: 'snx-test', useClaude: false })
    await waitFor(() => FakeSocket.last?.readyState === 1)
    const ws = FakeSocket.last!
    tap()
    await waitFor(() => bridge.footer.includes('Paused'))
    expect(bridge.audio.at(-1)).toEqual({ open: false, source: undefined })
    expect(bridge.header.endsWith('‖')).toBe(true)
    expect(ws.sent.map(m => (typeof m === 'string' ? m : ''))).toContain('{"type":"finalize"}')

    // While paused, stray frames are not forwarded.
    const before = ws.sent.length
    bridge.emit({ audioEvent: { audioPcm: new Uint8Array(10), source: 'glasses' } })
    expect(ws.sent.length).toBe(before)

    tap()
    await waitFor(() => bridge.header.endsWith('●'))
    expect(bridge.audio.at(-1)).toEqual({ open: true, source: 'glasses' })
  })
})
