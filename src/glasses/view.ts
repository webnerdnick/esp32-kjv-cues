// Owns every bridge call that draws on the glasses.
//
// BLE is slow and concurrent bridge calls can drop the connection, so updates
// are coalesced per container and sent one at a time, each with a timeout.

import {
  CreateStartUpPageContainer,
  TextContainerProperty,
  TextContainerUpgrade,
  type EvenAppBridge,
} from '@evenrealities/even_hub_sdk'
import { BODY, FOOTER, HEADER, type Box } from './layout'

const CALL_TIMEOUT_MS = 4000
const MIN_GAP_MS = 120

// Text brightness 0–4 (SDK `textColor`). Dim chrome, bright scripture.
const DIM = 2
const BRIGHT = 4

function withTimeout<T>(p: Promise<T>, ms: number): Promise<T | 'timeout'> {
  return Promise.race([p, new Promise<'timeout'>(r => window.setTimeout(() => r('timeout'), ms))])
}

function container(box: Box, content: string, textColor: number, capture: boolean) {
  return new TextContainerProperty({
    xPosition: box.x,
    yPosition: box.y,
    width: box.w,
    height: box.h,
    borderWidth: 0,
    borderColor: 0,
    paddingLength: box.pad,
    containerID: box.id,
    containerName: box.name,
    content: content || ' ',
    isEventCapture: capture ? 1 : 0,
    textColor,
  })
}

export class GlassesView {
  private desired = new Map<number, string>()
  private sent = new Map<number, string>()
  private pumping = false
  private failures = 0
  private boxes = new Map([HEADER, BODY, FOOTER].map(b => [b.id, b]))

  constructor(private bridge: EvenAppBridge) {}

  /** Create the page. Must succeed before the glasses mic can open. */
  async init(header: string, body: string, footer: string): Promise<boolean> {
    const result = await this.bridge.createStartUpPageContainer(
      new CreateStartUpPageContainer({
        containerTotalNum: 3,
        textObject: [
          container(HEADER, header, DIM, false),
          // The verse body takes input: tap / swipe / double-tap.
          container(BODY, body, BRIGHT, true),
          container(FOOTER, footer, DIM, false),
        ],
      }),
    )
    if (result !== 0) return false
    this.sent.set(HEADER.id, header)
    this.sent.set(BODY.id, body)
    this.sent.set(FOOTER.id, footer)
    return true
  }

  set(box: Box, content: string) {
    this.desired.set(box.id, content || ' ')
    void this.pump()
  }

  private async pump() {
    if (this.pumping) return
    this.pumping = true
    try {
      // Body first: it's what the wearer is waiting for.
      for (;;) {
        const id = [BODY.id, HEADER.id, FOOTER.id].find(i => this.desired.has(i) && this.desired.get(i) !== this.sent.get(i))
        if (id === undefined) break
        const box = this.boxes.get(id)!
        const content = this.desired.get(id)!
        const ok = await withTimeout(
          this.bridge.textContainerUpgrade(
            new TextContainerUpgrade({ containerID: box.id, containerName: box.name, content }),
          ),
          CALL_TIMEOUT_MS,
        )
        if (ok === true) {
          this.sent.set(id, content)
          this.failures = 0
        } else if (++this.failures >= 3) {
          // Give up on this content; the next change will try again.
          this.sent.set(id, content)
          this.failures = 0
        } else {
          await new Promise(r => window.setTimeout(r, 500))
        }
        await new Promise(r => window.setTimeout(r, MIN_GAP_MS))
      }
    } finally {
      this.pumping = false
    }
  }
}
