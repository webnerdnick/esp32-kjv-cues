# KJV Cues

> **ESP32 fork.** This repo ports KJV Cues to the Waveshare ESP32-S3-Touch-AMOLED-1.8 as standalone firmware. That firmware lives in [`firmware/`](firmware/README.md). The TypeScript G2 app below stays here: it generates the bundled verse data and serves as the reference implementation the C++ port is tested against. The original glasses app is at [webnerdnick/kjv-cues](https://github.com/webnerdnick/kjv-cues).

An Even Hub plugin for the Even Realities G2. It listens to the conversation you're in, like Conversate, and quietly shows relevant King James Bible verses on the glasses.

```
┌──────────────────────────────────────────────────────────┐
│ Phil 4:6-7 · Worry                                3/5 ●  │  reference · why · position · mic
│ Be careful for nothing; but in every thing by prayer     │
│ and supplication with thanksgiving let your requests     │  verse text (bright)
│ be made known unto God. And the peace of God, which      │
│ passeth all understanding, shall keep your hearts and…   │
│                                                          │
│ › …and honestly I've been so stressed about the move     │  latest words heard (dim)
└──────────────────────────────────────────────────────────┘
```

**On the glasses:** swipe up/down to browse earlier and later verses, tap to pause or resume listening, and double-tap to exit.
**On the phone:** shows the full text, history (tap an entry to put it on the glasses), a box for typing test sentences, and settings.

## How verses are chosen

| Source | When | Needs |
|---|---|---|
| **Mentioned** | Someone cites a reference, such as "John 3:16", "First Corinthians 13 verses 4 through 7" or "Psalm 23". | Nothing. Instant. |
| **Claude** | Every 20 s at most, once 15+ new words have been heard. Claude reads the last ~1,500 characters and picks up to 2 passages, or none for small talk. | Anthropic key |
| **Topic** | Modern phrasing maps to well-known verses, for example "stressed" → Phil 4:6-7 and "burnt out" → Isa 40:31. There are 45 hand-curated topics in [src/bible/topics.ts](src/bible/topics.ts). | Nothing. Offline. |
| **Word match** | BM25 full-text search over all 31,102 verses catches paraphrased scripture, such as "the shepherd leaves the ninety and nine" → Luke 15:4. | Nothing. Offline. |

With an Anthropic key, Claude replaces the topic and word-match sources. If a Claude call fails, the app falls back to them for two minutes.

**The displayed text always comes from the bundled KJV.** Claude only proposes references. Each one is checked against the bundled text, and any reference that doesn't exist is dropped, so the app can't misquote or invent a verse.

## Setup

```bash
npm install
npm test          # 54 tests: parsing, search, topics, layout, engine, and the full app against a fake bridge
npm run dev       # Vite on :5173
```

Keys can be entered in the phone app's **Settings**, where they're stored with the Even app's storage. For development, you can also put them in `.env.local` (see [.env.example](.env.example)).

- **Soniox** (required to listen): real-time speech-to-text with `stt-rt-v5`. The 66 book names are sent as context terms, which helps it recognize names like "Habakkuk". Get a key at soniox.com.
- **Anthropic** (optional): context-aware suggestions from `claude-opus-5-5` at low effort. Without it, matching is fully offline.

Without a Soniox key, the app still runs. Type into **Try it** on the phone screen to exercise the whole suggestion pipeline.

### Simulator

```bash
npm run dev
npm run simulate      # evenhub-simulator http://localhost:5173
```

On Linux, the simulator needs WebKitGTK: `sudo apt install libwebkit2gtk-4.1-0`. In the simulator, the arrow keys swipe, a click taps, and a double-click double-taps.

### Real glasses

```bash
npm run dev
npx evenhub qr --url http://<your-computer-ip>:5173
```

Scan the code with the Even app. On **WSL**, your phone can't reach the WSL address directly. Either enable mirrored networking (`networkingMode=mirrored` in `.wslconfig`) or forward the port from Windows:

```powershell
netsh interface portproxy add v4tov4 listenport=5173 connectport=5173 connectaddress=<wsl-ip>
```

### Package for Even Hub

```bash
npm run pack     # → kjv-cues.ehpk
```

## Before publishing: API keys

The plugin runs entirely inside the phone's WebView, and both services are called directly from there.

- **Keys typed into Settings** stay on that phone. That's fine for personal use and sideloading.
- **Keys in `.env.local` are compiled into the bundle.** Never pack and share a build made with real keys there.
- **For a public Even Hub release**, put a small proxy between the app and the services, for example a Cloudflare Worker. The proxy should hold your keys, mint Soniox [temporary API keys](https://soniox.com/docs/guides/temporary-api-keys), and forward Claude requests. Soniox's own docs describe temporary keys as the safe way for a client app to connect. Then change the `network` whitelist in [app.json](app.json) to the proxy's host.

**Cost:** Claude runs at most every 20 seconds (configurable). Each call sends about 1,000 input tokens and returns a short structured answer, roughly 1¢ per call at current Opus 5.5 pricing. That works out to at most about $2 per hour of nonstop talk, and less in practice because calls only fire after new speech. Soniox bills per streamed audio minute. Tapping to pause stops sending audio; the connection stays open with a keepalive.

## Project layout

```
src/
  main.ts              wiring: bridge, mic → STT → engine → glasses, gestures, lifecycle
  bible/
    kjv.ts             loads public/kjv.json; lookup, range validation, reference parsing
    books.ts           66 books with spoken and abbreviated aliases
    refs.ts            finds references in speech ("john three sixteen" → John 3:16)
    text.ts            tokenizer and stemmer that folds KJV -eth/-est forms
    search.ts          BM25 index over every verse (~150 ms to build)
    topics.ts          curated modern-phrase → verse table
  suggest/
    engine.ts          picks what to show, when, and avoids repeats
    claude.ts          Claude structured-output call (references only)
  asr/
    stt.ts             provider-agnostic STT interface (same shape as the Even ASR template)
    soniox.ts          Soniox WebSocket client: token stream → segments, reconnect, keepalive
  glasses/
    layout.ts          576×288 layout, measured with the firmware font (@evenrealities/pretext)
    screens.ts         header / body / footer text for each state
    view.ts            serialized, coalesced BLE writes with timeouts
  ui.ts, settings.ts   phone screen and persisted settings
scripts/
  build-kjv.mjs        regenerates public/kjv.json from a public-domain KJV source
  dump-topics.test.ts  prints every curated verse for review
  probe-search.test.ts prints search hits for sample conversations
```

To swap speech providers, implement `SttClient` from [src/asr/stt.ts](src/asr/stt.ts) and add the provider's host to `app.json`.

The KJV text is public domain (in the US); it is built from [thiagobodruk/bible](https://github.com/thiagobodruk/bible), with punctuation normalized to ASCII for the glasses font.
