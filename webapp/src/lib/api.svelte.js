// Access to the API of the device. Every request that changes something carries the
// X-Spulwart header (protection against foreign pages, see web.cpp).
import { saved, sending } from './unsaved.js';

export const session = $state({ known: false, password_set: false, open: false, authorized: false });

// Every request is aborted after `timeout` ms (device restarting, no signal):
// otherwise hanging requests pile up in the browser.
export async function api(path, body, { timeout = 15000, sent = body === undefined ? [] : sending() } = {}) {
  const ctl = new AbortController();
  const timer = setTimeout(() => ctl.abort(), timeout);
  const opt = body === undefined ? { signal: ctl.signal } : {
    method: 'POST',
    headers: { 'X-Spulwart': '1', 'Content-Type': 'application/json' },
    body: JSON.stringify(body),
    signal: ctl.signal,
  };
  let r;
  let data = {};
  let parsed = true;
  try {
    r = await fetch(path, opt);
    try { data = await r.json(); } catch { parsed = false; /* empty or aborted */ }
  } catch {
    return { ok: false, status: 0, data: { error: ctl.signal.aborted ? 'timeout' : 'network' } };
  } finally {
    clearTimeout(timer);
  }
  if (r.status === 401 && path !== '/api/login') session.authorized = false;
  // Every API response is JSON: a truncated body counts as an error, otherwise
  // the page would see "successful, but empty" (e.g. consumption without `current`).
  if (r.ok && !parsed) return { ok: false, status: r.status, data: { error: ctl.signal.aborted ? 'timeout' : 'network' } };
  if (r.ok) saved(sent);
  return { ok: r.ok, status: r.status, data };
}

// Polls regularly. The next round starts only `everyMs` (number or function) after the end of
// the previous one (finished or aborted), never in parallel. No polling while the page is
// hidden. Returns a function to stop it (for onMount).
export function poll(fn, everyMs) {
  let stopped = false;
  let timer = null;
  async function round() {
    timer = null;
    if (document.visibilityState === 'visible') {
      try { await fn(); } catch { /* the next round tries again */ }
    }
    if (!stopped) timer = setTimeout(round, typeof everyMs === 'function' ? everyMs() : everyMs);
  }
  round();
  return () => {
    stopped = true;
    if (timer) clearTimeout(timer);
  };
}

// Send raw data (file import), optionally with progress.
export function upload(path, file, onProgress) {
  return new Promise((resolve) => {
    const x = new XMLHttpRequest();
    x.open('POST', path);
    x.setRequestHeader('X-Spulwart', '1');
    if (onProgress) x.upload.onprogress = (e) => { if (e.lengthComputable) onProgress(e.loaded * 100 / e.total); };
    x.onload = () => {
      let data = {};
      try { data = JSON.parse(x.responseText); } catch { /* empty */ }
      if (x.status === 401) session.authorized = false;
      resolve({ ok: x.status === 200, status: x.status, data });
    };
    x.onerror = () => resolve({ ok: false, status: 0, data: { error: 'network' } });
    x.send(file);
  });
}

export async function refreshSession() {
  const r = await api('/api/session');
  if (r.ok) Object.assign(session, r.data, { known: true });
  return session;
}

// Downloads a response as a file.
export async function downloadPost(path, body, filename) {
  const r = await fetch(path, {
    method: 'POST',
    headers: { 'X-Spulwart': '1', 'Content-Type': 'application/json' },
    body: JSON.stringify(body),
  });
  if (!r.ok) {
    let data = {};
    try { data = await r.json(); } catch { /* empty */ }
    if (r.status === 401) session.authorized = false;
    return { ok: false, data };
  }
  saveBlob(await r.blob(), filename);
  return { ok: true, data: {} };
}

export function saveBlob(blob, filename) {
  const u = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = u;
  a.download = filename;
  document.body.appendChild(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(u), 1000);
}

export const today = () => new Date().toISOString().slice(0, 10);
