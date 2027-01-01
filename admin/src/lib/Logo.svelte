<script lang="ts">
  let { size = 40 }: { size?: number } = $props()
</script>

<span
  class="logo"
  style={`width:${size}px;height:${Math.round(size * 1.09)}px`}
  aria-hidden="true"
></span>

<style>
  .logo {
    display: inline-block;
    background: var(--mb-mantis);
    mask: url("/mb/mantisbase.svg") center / contain no-repeat;
    -webkit-mask: url("/mb/mantisbase.svg") center / contain no-repeat;
  }
</style>
