import { AudioInputSource, OsEventTypeList, waitForEvenAppBridge } from '@evenrealities/even_hub_sdk'
import { startSoniox } from './asr/soniox'
import type { SttClient } from './asr/stt'
import { Kjv } from './bible/kjv'
import { VerseIndex } from './bible/search'
import { FOOTER, HEADER, BODY } from './glasses/layout'
import { footer, suggestionBody, suggestionHeader, welcomeBody, welcomeHeader, type MicState } from './glasses/screens'
import { GlassesView } from './glasses/view'
import { loadSettings, saveSettings, type Settings } from './settings'
import { ClaudeSuggester } from './suggest/claude'
import { SuggestionEngine, type Suggestion } from './suggest/engine'
import * as ui from './ui'

// ── State ───────────────────────────────────────────────────────────────────
let settings: Settings
let engine: SuggestionEngine
let stt: SttClient | null = null
let mic: MicState = 'off'
let sttStatus: 'connecting' | 'open' | 'reconnecting' | 'closed' = 'closed'
/** Suggestion being shown; null = follow the newest. */
let cursorId: number | null = null
let heardFinal = ''
let heardInterim = ''

ui.mountUi({
  onSaveSettings: s => void applySettings(s),
  onTryText: text => {
    heardFinal = heardFinal ? `${heardFinal} ${text}` : text
    heardInterim = ''
    ui.setHeard(heardFinal, heardInterim)
    engine?.addFinal(text)
    renderFooter()
  },
  onPick: id => {
    cursorId = id
    render()
  },
  onToggleMic: () => void toggleMic(),
})
ui.setStatus('starting', 'Loading…')

// The KJV text and index load while the bridge connects.
const kjvReady = Kjv.load().then(kjv => ({ kjv, index: new VerseIndex(kjv) }))
const bridge = await waitForEvenAppBridge()
const view = new GlassesView(bridge)

settings = await loadSettings(bridge)
ui.fillSettings(settings)

const created = await view.init(welcomeHeader('off'), welcomeBody(), footer('', 'Loading the King James Bible…'))
if (!created) {
  ui.setStatus('error', 'Glasses error')
  ui.setNotice('Could not create the glasses display. Check that your G2 is connected, then reopen KJV Cues.')
}

let kjv: Kjv
let index: VerseIndex
try {
  ;({ kjv, index } = await kjvReady)
} catch (err) {
  ui.setStatus('error', 'Load failed')
  ui.setNotice(`Could not load the KJV text: ${(err as Error).message}`)
  throw err
}

engine = new SuggestionEngine({
  kjv,
  index,
  claude: makeClaude(settings),
  claudeIntervalMs: settings.claudeIntervalSec * 1000,
  onSuggest: onSuggestions,
  onError: err => {
    console.error('Claude error:', err)
    ui.setNotice(`Claude is unavailable (${(err as Error)?.message ?? err}). Using offline matching for a couple of minutes.`)
  },
})

await startListening()
render()

// ── Suggestions & rendering ─────────────────────────────────────────────────
function makeClaude(s: Settings): ClaudeSuggester | null {
  return s.useClaude && s.anthropicKey ? new ClaudeSuggester(s.anthropicKey) : null
}

function onSuggestions(_: Suggestion[]) {
  // While browsing older verses, stay put — the header count shows new ones arrived.
  ui.setNotice(null)
  render()
}

function current(): { s: Suggestion; position: number } | null {
  const history = engine?.history ?? []
  if (!history.length) return null
  let i = cursorId === null ? -1 : history.findIndex(s => s.id === cursorId)
  if (i < 0) {
    cursorId = null
    i = history.length - 1
  }
  return { s: history[i], position: i + 1 }
}

function render() {
  const cur = current()
  if (cur) {
    view.set(HEADER, suggestionHeader(cur.s, cur.position, engine.history.length, mic))
    view.set(BODY, suggestionBody(cur.s))
    ui.showCurrent(cur.s)
  } else {
    view.set(HEADER, welcomeHeader(mic))
    view.set(BODY, welcomeBody())
  }
  ui.renderHistory(engine?.history ?? [], cur?.s.id ?? null)
  renderFooter()
}

function renderFooter() {
  let status: string | undefined
  if (!settings.sonioxKey) status = 'Add a Soniox key in the phone app to listen'
  else if (mic === 'paused') status = 'Paused · tap to resume'
  else if (sttStatus === 'reconnecting') status = 'Reconnecting…'
  else if (sttStatus === 'closed' && mic === 'off') status = 'Not listening · check settings on phone'
  const heard = `${heardFinal.slice(-300)} ${heardInterim}`
  view.set(FOOTER, footer(heard, status))
}

function move(delta: number) {
  const history = engine.history
  if (!history.length) return
  const cur = current()!
  const next = Math.max(0, Math.min(history.length - 1, cur.position - 1 + delta))
  cursorId = next === history.length - 1 ? null : history[next].id
  render()
}

// ── Audio ───────────────────────────────────────────────────────────────────
async function startListening() {
  stopListening()
  if (!settings.sonioxKey) {
    mic = 'off'
    ui.setStatus('setup', 'Setup needed')
    ui.setNotice('Add a Soniox API key in Settings so KJV Cues can hear the conversation. You can try it now by typing below.')
    return
  }

  stt = startSoniox(settings.sonioxKey, {
    onSnapshot: snap => {
      heardFinal = snap.finalText
      heardInterim = snap.interimText
      ui.setHeard(heardFinal, heardInterim)
      if (snap.newFinal) engine.addFinal(snap.newFinal)
      renderFooter()
    },
    onStatus: status => {
      sttStatus = status
      if (status === 'reconnecting') ui.setStatus('starting', 'Reconnecting')
      if (status === 'open' && mic === 'listening') ui.setStatus('listening', 'Listening')
      renderFooter()
    },
    onError: err => {
      console.error('STT error:', err)
      ui.setStatus('error', 'Speech error')
      ui.setNotice((err as Error)?.message ?? String(err))
    },
  })

  const source = settings.mic === 'phone' ? AudioInputSource.Phone : AudioInputSource.Glasses
  const opened = await bridge.audioControl(true, source)
  if (!opened) {
    mic = 'off'
    ui.setStatus('error', 'Mic error')
    ui.setNotice(`Could not open the ${settings.mic} microphone.`)
    return
  }
  mic = 'listening'
  ui.setStatus('listening', 'Listening')
}

function stopListening() {
  if (mic !== 'off') void bridge.audioControl(false)
  stt?.close()
  stt = null
  sttStatus = 'closed'
  mic = 'off'
}

async function toggleMic() {
  if (mic === 'off') {
    if (settings.sonioxKey) await startListening()
  } else if (mic === 'listening') {
    await bridge.audioControl(false)
    stt?.pause()
    mic = 'paused'
    ui.setStatus('paused', 'Paused')
  } else {
    stt?.resume()
    const source = settings.mic === 'phone' ? AudioInputSource.Phone : AudioInputSource.Glasses
    await bridge.audioControl(true, source)
    mic = 'listening'
    ui.setStatus('listening', 'Listening')
  }
  render()
}

async function applySettings(next: Settings) {
  const audioChanged = next.sonioxKey !== settings.sonioxKey || next.mic !== settings.mic
  settings = next
  const saved = await saveSettings(bridge, next)
  engine.setClaude(makeClaude(next))
  if (audioChanged || mic === 'off') await startListening()
  ui.setNotice(saved ? null : 'Settings could not be saved on this phone; they will last until you close the app.')
  render()
}

// ── Input & lifecycle ───────────────────────────────────────────────────────
// CLICK_EVENT is 0 and protobuf drops zero values, so a tap arrives with
// `eventType` undefined. Resolve the default inside the envelope check, or
// every audio frame (which has no sysEvent) would read as a tap.
function eventTypeOf(envelope?: { eventType?: OsEventTypeList }): OsEventTypeList | null {
  if (!envelope) return null
  return envelope.eventType ?? OsEventTypeList.CLICK_EVENT
}

let cleanedUp = false
function cleanup() {
  if (cleanedUp) return
  cleanedUp = true
  stopListening()
  unsubscribe()
}

const unsubscribe = bridge.onEvenHubEvent(event => {
  const pcm = event.audioEvent?.audioPcm
  if (pcm) {
    if (mic === 'listening') stt?.sendPcm(pcm)
    return
  }

  const sys = eventTypeOf(event.sysEvent)
  const text = eventTypeOf(event.textEvent)

  // Exit must always work, whichever envelope it arrives in.
  if (sys === OsEventTypeList.DOUBLE_CLICK_EVENT || text === OsEventTypeList.DOUBLE_CLICK_EVENT) {
    void bridge.shutDownPageContainer(1)
    return
  }
  if (text === OsEventTypeList.SCROLL_TOP_EVENT) return move(-1) // swipe up → earlier
  if (text === OsEventTypeList.SCROLL_BOTTOM_EVENT) return move(1) // swipe down → later
  if (sys === OsEventTypeList.CLICK_EVENT || text === OsEventTypeList.CLICK_EVENT) {
    void toggleMic()
    return
  }
  if (sys === OsEventTypeList.FOREGROUND_ENTER_EVENT) render()
  if (sys === OsEventTypeList.SYSTEM_EXIT_EVENT || sys === OsEventTypeList.ABNORMAL_EXIT_EVENT) cleanup()
})

window.addEventListener('beforeunload', cleanup)
