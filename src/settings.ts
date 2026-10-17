// User settings, persisted in the Even app's storage via the bridge.
// `.env.local` values (VITE_*) act as defaults for development.

import type { EvenAppBridge } from '@evenrealities/even_hub_sdk'

export interface Settings {
  sonioxKey: string
  anthropicKey: string
  /** Use Claude for context-aware suggestions when a key is set. */
  useClaude: boolean
  /** Minimum seconds between Claude calls. */
  claudeIntervalSec: number
  /** Which mic to listen on. */
  mic: 'glasses' | 'phone'
}

const KEY = 'kjvcues.settings'

export const DEFAULTS: Settings = {
  sonioxKey: (import.meta.env.VITE_SONIOX_API_KEY as string | undefined) ?? '',
  anthropicKey: (import.meta.env.VITE_ANTHROPIC_API_KEY as string | undefined) ?? '',
  useClaude: true,
  claudeIntervalSec: 20,
  mic: 'glasses',
}

export async function loadSettings(bridge: EvenAppBridge): Promise<Settings> {
  try {
    const raw = await bridge.getLocalStorage(KEY)
    if (!raw) return { ...DEFAULTS }
    const saved = JSON.parse(raw) as Partial<Settings>
    return {
      ...DEFAULTS,
      ...saved,
      // An empty saved key shouldn't hide a dev default.
      sonioxKey: saved.sonioxKey || DEFAULTS.sonioxKey,
      anthropicKey: saved.anthropicKey || DEFAULTS.anthropicKey,
    }
  } catch {
    return { ...DEFAULTS }
  }
}

export async function saveSettings(bridge: EvenAppBridge, settings: Settings): Promise<boolean> {
  return bridge.setLocalStorage(KEY, JSON.stringify(settings))
}
