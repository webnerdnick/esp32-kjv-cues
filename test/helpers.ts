import { readFileSync } from 'node:fs'
import { Kjv } from '../src/bible/kjv'

let cached: Kjv | null = null

export function loadKjv(): Kjv {
  if (!cached) {
    const data = JSON.parse(readFileSync(new URL('../public/kjv.json', import.meta.url), 'utf8'))
    cached = new Kjv(data.books)
  }
  return cached
}
