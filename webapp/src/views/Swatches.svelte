<script>
  // Color swatches of a spool, translucent ones on top of a checkerboard.
  import { swatch } from '../lib/spools.js';
  let { spool } = $props();
</script>

<span class="swatches">{#each spool.colors ?? [] as _, i (i)}<span class="swatch" style:background={swatch(spool, i)}></span>{/each}</span>
