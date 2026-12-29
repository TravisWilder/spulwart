// Pictures of empty spools in the public repository (docs/img/spools/, list in spools.json there). A spool type
// only keeps the short name of its picture, the browser loads it from GitHub. Tested with node (tests/photos.test.mjs).
import { projectUrl } from './project.js';

const ID = /^[a-z0-9][a-z0-9-]{0,39}$/;
export const photoId = (v) => (typeof v === 'string' && ID.test(v) ? v : '');

// Folder with the pictures; '' = this firmware does not belong to a repository on GitHub.
export function photoBase(source) {
  const m = projectUrl(source).match(/^https:\/\/github\.com\/([\w.-]+\/[\w.-]+)$/);
  return m ? `https://raw.githubusercontent.com/${m[1]}/HEAD/docs/img/spools/` : '';
}
export const photoUrl = (source, id) => (photoBase(source) && photoId(id) ? `${photoBase(source)}${id}.jpg` : '');

// Check the list that was loaded: [{ id, g, name }] in the language of the page.
export function validPhotos(d, lang) {
  const out = new Map();
  for (const x of Array.isArray(d?.spools) ? d.spools : []) {
    const id = photoId(x?.id), name = x?.[lang === 'de' ? 'de' : 'en'];
    if (id && typeof name === 'string' && name.trim() && Number.isInteger(x.g) && x.g >= 5 && x.g <= 5000) out.set(id, { id, g: x.g, name: name.trim().slice(0, 40) });
  }
  return [...out.values()].slice(0, 200);
}
