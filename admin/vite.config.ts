import { svelte } from '@sveltejs/vite-plugin-svelte'
import { defineConfig } from 'vite'

const mantisPort = process.env.MANTIS_PORT || '7070'
const mantisTarget = (process.env.MANTIS_PROXY_URL || `http://127.0.0.1:${mantisPort}`).replace(/\/+$/, '')

const demoEnabled = ['1', 'true', 'yes', 'on', 't'].includes((process.env.MB_DEMO ?? '').toLowerCase())

export default defineConfig({
  base: '/mb/',
  plugins: [
    svelte(),
    {
      // Mirrors the server-side MB_DEMO marker during local development only.
      name: 'mb-demo',
      apply: 'serve',
      transformIndexHtml: () =>
        demoEnabled ? [{ tag: 'meta', attrs: { name: 'mb-demo', content: '1' }, injectTo: 'head' }] : [],
    },
  ],
  server: {
    port: 5173,
    proxy: {
      '/api': {
        target: mantisTarget,
        changeOrigin: true,
        ws: true,
      },
    },
  },
  preview: {
    port: 4173,
    proxy: {
      '/api': {
        target: mantisTarget,
        changeOrigin: true,
        ws: true,
      },
    },
  },
})
