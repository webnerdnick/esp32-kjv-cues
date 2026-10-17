/// <reference types="vitest/config" />
import { defineConfig } from 'vite'

export default defineConfig({
  // Relative asset paths: the packed .ehpk is served from an app-specific root.
  base: './',
  server: { host: true, port: 5173 },
  build: { target: 'esnext' },
  // scripts/*.test.ts are manual review tools, not part of the suite.
  test: { include: ['test/**/*.test.ts'] },
})
