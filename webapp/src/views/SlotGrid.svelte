<script>
  // The AMS of a printer and its external spools side by side, each with its slots: status page and inventory.
  // groups: [{ key, name, trays }]; slot: snippet for one slot; head, below: snippets next to and below the name of a group.
  let { groups, slot, head, below } = $props();
</script>

<div class="room">
  <div class="units">
    {#each groups as g (g.key)}
      <div class={['unit', g.trays.length < 3 && 'small']}>
        <div class="unit-head"><b>{g.name}</b>{@render head?.(g)}</div>
        {@render below?.(g)}
        <div class="trays">
          {#each g.trays as tr (tr.slot)}{@render slot(tr)}{/each}
        </div>
      </div>
    {/each}
  </div>
</div>

<style>
  .units { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); margin-top: 14px; gap: 10px; }
  .unit { padding: 10px; border: 1px solid var(--line); border-radius: 8px; min-width: 0; }
  .unit-head { display: flex; flex-wrap: wrap; gap: 4px 8px; align-items: center; min-height: 30px; }
  .trays { display: grid; grid-template-columns: repeat(4, minmax(0, 1fr)); gap: 4px; margin-top: 8px; }
  @media (max-width: 820px) { .units { grid-template-columns: minmax(0, 1fr); } }
  /* Enough room (wide page): as many side by side as fit; an AMS HT and external spools take less than an AMS with four slots. */
  .room { container-type: inline-size; }
  @container (min-width: 1440px) {
    .units { display: flex; flex-wrap: wrap; }
    .unit { flex: 1 1 365px; }
    .unit.small { flex: 0 1 305px; }
    .unit.small .trays { grid-template-columns: repeat(auto-fill, minmax(84px, 1fr)); }
  }
</style>
