// Provider-agnostic speech-to-text interface (implemented by soniox.ts), same shape as the official
// Even Hub ASR template so other providers can be dropped in.
//
// The G2 mic emits PCM s16le @ 16 kHz mono in ~100 ms chunks.

export interface SttSnapshot {
  /** Text the provider has committed since the stream started. */
  finalText: string
  /** Unstable tail that may still change. */
  interimText: string
  /** The newest committed segment, if this snapshot added one. */
  newFinal?: string
}

export interface SttClient {
  sendPcm(chunk: Uint8Array): void
  /** Keep the connection alive while the mic is paused. */
  pause(): void
  resume(): void
  close(): void
}

export interface SttCallbacks {
  onSnapshot(snap: SttSnapshot): void
  onStatus?(status: 'connecting' | 'open' | 'reconnecting' | 'closed'): void
  onError?(err: unknown): void
}
