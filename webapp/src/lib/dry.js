// Drying in the AMS: display and allowed range. The device checks every request itself once
// more against the inserted material (core::dry). Pure functions (tests/dry.test.mjs).

// "11:59"
export const leftText = (min) => `${Math.floor(min / 60)}:${String(min % 60).padStart(2, '0')}`;

// Keep the user's choice within the range allowed now; without a choice, the proposal.
export function clampChoice(dry, temp, hours) {
  const fit = (v, lo, hi) => Math.min(hi, Math.max(lo, v));
  return { temp: fit(temp || dry.temp, dry.min_temp, dry.max_temp), hours: fit(Math.round(hours) || dry.hours, 1, 24) };
}
