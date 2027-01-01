import { mount } from 'svelte'
import './app.css'
import App from './App.svelte'
import { applyAppearance, DEFAULT_PALETTE } from './lib/theme.svelte'
import { demoEnabled } from './lib/demo'

applyAppearance(DEFAULT_PALETTE, 'light')
document.documentElement.classList.toggle('mb-demo', demoEnabled)

const app = mount(App, {
  target: document.getElementById('app')!,
})

export default app
