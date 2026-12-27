<script lang="ts">
  import type { AuthFlags } from './types'

  let { auth = $bindable() }: { auth: AuthFlags } = $props()
</script>

<div>
  <label class="toggle-row">
    <span>Password</span>
    <input class="switch" type="checkbox" bind:checked={auth.password} />
  </label>
  <label class="toggle-row">
    <span>OTP email codes</span>
    <input class="switch" type="checkbox" bind:checked={auth.otp} />
  </label>
  <label class="toggle-row">
    <span>OAuth</span>
    <input class="switch" type="checkbox" bind:checked={auth.oauth} />
  </label>
  <label class="toggle-row">
    <span>Require verified email</span>
    <input class="switch" type="checkbox" bind:checked={auth.requireEmailVerification} />
  </label>
</div>
