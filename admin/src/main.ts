import { mount } from 'svelte'
import './app.css'
import App from './App.svelte'
import { applyTheme, readStoredTheme } from './lib/theme'

applyTheme(readStoredTheme())

const app = mount(App, {
  target: document.getElementById('app')!,
})

export default app
