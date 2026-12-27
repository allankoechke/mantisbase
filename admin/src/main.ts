import { mount } from 'svelte'
import './app.css'
import App from './App.svelte'
import { applyTheme, readStoredTheme } from './lib/theme'
import { demoEnabled } from './lib/demo'

applyTheme(readStoredTheme())
document.documentElement.classList.toggle('mb-demo', demoEnabled)

const app = mount(App, {
  target: document.getElementById('app')!,
})

export default app
