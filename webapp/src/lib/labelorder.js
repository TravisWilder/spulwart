// Sends an order for labels to the device and waits until Home Assistant has taken them all (labels.cpp).
import { api } from './api.svelte.js';

const pause = (ms) => new Promise((done) => setTimeout(done, ms));

// -> { sent, total } or { error, sent, total }
export async function labelOrder(path, body) {
  const before = await api('/api/label');
  const r = await api(path, body);
  if (!r.ok) return { error: r.data?.error || 'failed', sent: 0, total: 0 };
  for (let i = 0; i < 100; i++) {   // 20 labels at 4 s each at worst
    await pause(i < 4 ? 250 : 1000);
    const s = await api('/api/label');
    if (!s.ok || s.data.busy || s.data.seq === before.data?.seq) continue;
    return { sent: s.data.sent, total: s.data.total, ...(s.data.error ? { error: s.data.error } : {}) };
  }
  return { error: 'label_connect', sent: 0, total: 0 };
}
