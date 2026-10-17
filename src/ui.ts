// Phone-side companion screen inside the Even app WebView: the full text of
// each suggestion, history, a type-to-test box, and settings.

import type { Settings } from './settings'
import type { Suggestion } from './suggest/engine'

export type Status = 'starting' | 'listening' | 'paused' | 'setup' | 'error'

export interface UiHandlers {
  onSaveSettings(settings: Settings): void
  onTryText(text: string): void
  onPick(id: number): void
  onToggleMic(): void
}

const SOURCE_LABEL: Record<Suggestion['source'], string> = {
  mentioned: 'Mentioned',
  claude: 'Claude',
  topic: 'Topic',
  search: 'Word match',
}

const $ = <T extends HTMLElement>(sel: string) => document.querySelector<T>(sel)!

function esc(s: string): string {
  return s.replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' })[c]!)
}

export function mountUi(h: UiHandlers) {
  injectStyles()
  $('#app').innerHTML = `
    <main>
      <header class="top">
        <div>
          <h1>KJV Cues</h1>
          <p class="sub">Verses for the conversation you're in</p>
        </div>
        <button id="status" class="chip chip-starting" type="button">Starting…</button>
      </header>

      <p id="notice" class="notice" hidden></p>

      <section class="card current" aria-live="polite">
        <div class="current-meta"><span id="cur-ref">Waiting for conversation</span><span id="cur-src" class="tag" hidden></span></div>
        <p id="cur-text" class="verse">Suggestions appear here and on your glasses as people talk.</p>
        <p id="cur-reason" class="reason" hidden></p>
      </section>

      <section>
        <h2>Heard</h2>
        <p class="heard"><span id="heard-final"></span> <span id="heard-interim" class="interim"></span></p>
      </section>

      <section>
        <h2>Try it</h2>
        <form id="try" class="row">
          <input id="try-text" type="text" placeholder="Type something someone might say…" autocomplete="off" />
          <button type="submit" class="btn">Send</button>
        </form>
      </section>

      <section>
        <h2>Earlier</h2>
        <ol id="history" class="history"><li class="empty">Nothing yet.</li></ol>
      </section>

      <details id="settings-panel" class="card">
        <summary>Settings</summary>
        <form id="settings" class="settings">
          <label>Soniox API key <span class="hint">speech-to-text · required to listen</span>
            <input name="sonioxKey" type="password" autocomplete="off" spellcheck="false" />
          </label>
          <label>Anthropic API key <span class="hint">optional · smarter, context-aware picks</span>
            <input name="anthropicKey" type="password" autocomplete="off" spellcheck="false" />
          </label>
          <label class="check"><input name="useClaude" type="checkbox" /> Use Claude when a key is set</label>
          <label>Ask Claude at most every
            <select name="claudeIntervalSec">
              <option value="10">10 seconds</option>
              <option value="20">20 seconds</option>
              <option value="30">30 seconds</option>
              <option value="60">60 seconds</option>
            </select>
          </label>
          <label>Microphone
            <select name="mic">
              <option value="glasses">Glasses</option>
              <option value="phone">Phone</option>
            </select>
          </label>
          <p class="hint">Keys are stored in the Even app on this phone and sent only to Soniox and Anthropic. Without an Anthropic key, KJV Cues matches verses offline.</p>
          <button type="submit" class="btn btn-accent">Save</button>
        </form>
      </details>

      <footer class="foot">Glasses: swipe to browse · tap to pause · double-tap to exit</footer>
    </main>
  `

  $('#status').addEventListener('click', () => h.onToggleMic())
  $<HTMLFormElement>('#try').addEventListener('submit', e => {
    e.preventDefault()
    const input = $<HTMLInputElement>('#try-text')
    if (input.value.trim()) h.onTryText(input.value.trim())
    input.value = ''
  })
  $<HTMLFormElement>('#settings').addEventListener('submit', e => {
    e.preventDefault()
    const f = new FormData(e.target as HTMLFormElement)
    h.onSaveSettings({
      sonioxKey: String(f.get('sonioxKey') ?? '').trim(),
      anthropicKey: String(f.get('anthropicKey') ?? '').trim(),
      useClaude: f.get('useClaude') === 'on',
      claudeIntervalSec: Number(f.get('claudeIntervalSec') ?? 20),
      mic: f.get('mic') === 'phone' ? 'phone' : 'glasses',
    })
  })
  $('#history').addEventListener('click', e => {
    const li = (e.target as HTMLElement).closest<HTMLElement>('li[data-id]')
    if (li) h.onPick(Number(li.dataset.id))
  })
}

export function fillSettings(s: Settings) {
  const form = $<HTMLFormElement>('#settings')
  ;(form.elements.namedItem('sonioxKey') as HTMLInputElement).value = s.sonioxKey
  ;(form.elements.namedItem('anthropicKey') as HTMLInputElement).value = s.anthropicKey
  ;(form.elements.namedItem('useClaude') as HTMLInputElement).checked = s.useClaude
  ;(form.elements.namedItem('claudeIntervalSec') as HTMLSelectElement).value = String(s.claudeIntervalSec)
  ;(form.elements.namedItem('mic') as HTMLSelectElement).value = s.mic
  if (!s.sonioxKey) $<HTMLDetailsElement>('#settings-panel').open = true
}

export function setStatus(kind: Status, text: string) {
  const el = $('#status')
  el.className = `chip chip-${kind}`
  el.textContent = text
}

export function setNotice(text: string | null) {
  const el = $('#notice')
  el.hidden = !text
  el.textContent = text ?? ''
}

export function setHeard(finalText: string, interim: string) {
  // Show only the tail; the full transcript can run for an hour.
  $('#heard-final').textContent = finalText.length > 600 ? `…${finalText.slice(-600)}` : finalText
  $('#heard-interim').textContent = interim
}

export function showCurrent(s: Suggestion | null) {
  if (!s) return
  $('#cur-ref').textContent = s.passage.label
  const src = $('#cur-src')
  src.hidden = false
  src.textContent = SOURCE_LABEL[s.source]
  $('#cur-text').textContent = s.passage.text
  const reason = $('#cur-reason')
  reason.hidden = s.source === 'mentioned'
  reason.textContent = s.reason
}

export function renderHistory(items: Suggestion[], currentId: number | null) {
  const list = $('#history')
  if (!items.length) {
    list.innerHTML = '<li class="empty">Nothing yet.</li>'
    return
  }
  list.innerHTML = items
    .slice()
    .reverse()
    .map(
      s => `<li data-id="${s.id}" class="${s.id === currentId ? 'active' : ''}">
        <div class="h-ref">${esc(s.passage.label)} <span class="tag">${esc(SOURCE_LABEL[s.source])}</span></div>
        <div class="h-text">${esc(s.passage.text)}</div>
      </li>`,
    )
    .join('')
}

function injectStyles() {
  // Even app design tokens (light / dark). Glasses green never appears here.
  const css = `
    :root {
      --text: #232323; --text-dim: #7B7B7B; --bg: #FFFFFF; --surface: #EEEEEE;
      --input: rgba(35,35,35,0.08); --accent: #FEF991; --on-accent: #232323;
      --ok: #1E8E3E; --warn: #B26A00; --err: #D93025;
      color-scheme: light dark;
    }
    @media (prefers-color-scheme: dark) {
      :root { --text: #FFFFFF; --text-dim: #8A8A8A; --bg: #111111; --surface: #1A1A1A;
        --input: rgba(255,255,255,0.08); --ok: #6DD58C; --warn: #F2B84B; --err: #FF6B5E; }
    }
    * { box-sizing: border-box; }
    html, body { margin: 0; background: var(--bg); color: var(--text);
      font: 16px/1.45 "FK Grotesk Neue", -apple-system, BlinkMacSystemFont, system-ui, sans-serif;
      letter-spacing: -0.01em; -webkit-text-size-adjust: 100%; touch-action: manipulation; }
    main { max-width: 640px; margin: 0 auto; padding: 20px 20px 32px; display: flex; flex-direction: column; gap: 24px; }
    .top { display: flex; align-items: flex-start; justify-content: space-between; gap: 12px; }
    h1 { font-size: 24px; font-weight: 600; letter-spacing: -0.02em; margin: 0; }
    h2 { font-size: 11px; font-weight: 500; letter-spacing: 0.04em; text-transform: uppercase; color: var(--text-dim); margin: 0 0 8px; }
    .sub { margin: 2px 0 0; font-size: 13px; color: var(--text-dim); }
    .chip { font: 500 11px/1 inherit; letter-spacing: 0.04em; text-transform: uppercase; padding: 8px 12px;
      border-radius: 999px; border: 1px solid currentColor; background: transparent; white-space: nowrap; }
    .chip-starting { color: var(--text-dim); }
    .chip-listening { color: var(--ok); }
    .chip-paused { color: var(--text-dim); }
    .chip-setup { color: var(--warn); }
    .chip-error { color: var(--err); }
    .notice { margin: 0; padding: 12px 16px; border-radius: 12px; background: var(--input); font-size: 13px; }
    .card { background: var(--surface); border-radius: 16px; padding: 16px; }
    .current-meta { display: flex; justify-content: space-between; align-items: center; gap: 8px; font-weight: 600; font-size: 18px; letter-spacing: -0.01em; }
    .verse { font-size: 18px; line-height: 1.5; margin: 8px 0 0; }
    .reason { margin: 8px 0 0; font-size: 13px; color: var(--text-dim); }
    .tag { font: 500 11px/1 inherit; letter-spacing: 0.04em; text-transform: uppercase; color: var(--text-dim);
      padding: 4px 8px; border-radius: 999px; background: var(--input); }
    .heard { margin: 0; font-size: 13px; color: var(--text); }
    .interim { color: var(--text-dim); }
    .row { display: flex; gap: 8px; }
    input[type=text], input[type=password], select { flex: 1; min-width: 0; width: 100%; font: inherit; color: var(--text);
      background: var(--input); border: 0; border-radius: 12px; padding: 12px; }
    .btn { font: 500 16px/1 inherit; border: 0; border-radius: 12px; padding: 12px 16px; background: var(--input); color: var(--text); }
    .btn-accent { background: var(--accent); color: var(--on-accent); }
    .history { list-style: none; margin: 0; padding: 0; display: flex; flex-direction: column; gap: 8px; }
    .history li { background: var(--surface); border-radius: 12px; padding: 12px 16px; border: 1px solid transparent; }
    .history li.active { border-color: var(--text-dim); }
    .history li.empty { color: var(--text-dim); font-size: 13px; }
    .h-ref { font-weight: 600; display: flex; gap: 8px; align-items: center; }
    .h-text { font-size: 13px; color: var(--text-dim); margin-top: 4px; display: -webkit-box; -webkit-line-clamp: 2; -webkit-box-orient: vertical; overflow: hidden; }
    summary { font-weight: 600; cursor: pointer; }
    .settings { display: flex; flex-direction: column; gap: 16px; margin-top: 16px; }
    .settings label { display: flex; flex-direction: column; gap: 6px; font-size: 13px; font-weight: 500; }
    .settings label.check { flex-direction: row; align-items: center; gap: 8px; }
    .hint { font-weight: 400; color: var(--text-dim); font-size: 13px; margin: 0; }
    .foot { font-size: 13px; color: var(--text-dim); text-align: center; }
  `
  const style = document.createElement('style')
  style.textContent = css
  document.head.appendChild(style)
}
