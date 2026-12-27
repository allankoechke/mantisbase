import { svelte } from '@sveltejs/vite-plugin-svelte'
import { defineConfig } from 'vite'

const mantisPort = process.env.MANTIS_PORT || '7070'
const mantisTarget = (process.env.MANTIS_PROXY_URL || `http://127.0.0.1:${mantisPort}`).replace(/\/+$/, '')

export default defineConfig({
  base: '/mb/',
  plugins: [svelte()],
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
