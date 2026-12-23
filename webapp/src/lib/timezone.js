// Time zones: city (IANA name, e.g. Europe/Berlin) <-> POSIX rule the device uses.
import { RULES, ALIASES } from './tzdata.js';

const byName = new Map();
for (const [posix, zones] of Object.entries(RULES)) for (const name of zones.split(' ')) byName.set(name, posix);

// Regions in the order they are offered.
export const regions = ['Europe', 'America', 'Asia', 'Africa', 'Australia', 'Pacific', 'Atlantic', 'Indian', 'Arctic', 'Antarctica', 'Etc'];
export const regionOf = (name) => name.slice(0, name.indexOf('/'));

const german = {
  'Europe/Athens': 'Athen', 'Europe/Belgrade': 'Belgrad', 'Europe/Brussels': 'Brüssel', 'Europe/Bucharest': 'Bukarest',
  'Europe/Busingen': 'Büsingen', 'Europe/Copenhagen': 'Kopenhagen', 'Europe/Kyiv': 'Kiew', 'Europe/Lisbon': 'Lissabon',
  'Europe/Luxembourg': 'Luxemburg', 'Europe/Moscow': 'Moskau', 'Europe/Prague': 'Prag', 'Europe/Rome': 'Rom', 'Europe/Vatican': 'Vatikan',
  'Europe/Vienna': 'Wien', 'Europe/Warsaw': 'Warschau', 'Europe/Zurich': 'Zürich',
};

// "America/Argentina/Buenos_Aires" -> "Argentina / Buenos Aires"
export function cityLabel(name, lang) {
  if (lang === 'de' && german[name]) return german[name];
  return name.slice(name.indexOf('/') + 1).replaceAll('_', ' ').replaceAll('/', ' / ');
}

export function zonesIn(region, lang) {
  return [...byName.keys()].filter((n) => regionOf(n) === region)
    .map((name) => ({ name, label: cityLabel(name, lang) }))
    .sort((a, b) => a.label.localeCompare(b.label, lang));
}

export function find(name) {
  const n = ALIASES[name] ?? name;
  return byName.has(n) ? { name: n, posix: byName.get(n) } : null;
}

// Time zone of the browser, or null if it is not in the table.
export function browserZone() {
  try {
    return find(Intl.DateTimeFormat().resolvedOptions().timeZone);
  } catch {
    return null;
  }
}

// Which city is set? Without a matching name (setting from before 0.18, or entered by
// hand) the browser's city if it has the same rule, otherwise the first one for the rule.
// null: custom rule that belongs to no city.
export function resolve(posix, name, browser = browserZone()) {
  if (name && byName.get(name) === posix) return name;
  if (browser && browser.posix === posix) return browser.name;
  return Object.hasOwn(RULES, posix) ? RULES[posix].split(' ')[0] : null;
}

// Local time there with its offset from UTC, e.g. "10:41 (UTC+1)"; empty if the browser does not know the city.
export function timeThere(name, lang, now = new Date()) {
  try {
    const time = now.toLocaleTimeString(lang, { timeZone: name, hour: '2-digit', minute: '2-digit' });
    const off = new Intl.DateTimeFormat('en', { timeZone: name, timeZoneName: 'shortOffset' }).formatToParts(now)
      .find((p) => p.type === 'timeZoneName').value.replace('GMT', 'UTC');
    return `${time} (${off})`;
  } catch {
    return '';
  }
}
