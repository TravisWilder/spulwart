// Links to the public repository: page "Info", list of empty spools (tests/project.test.mjs).

// The repository comes from the built-in update source, https://…/releases/latest/download/update.json,
// so that its address stands in one place only. '' = that source does not belong to a repository.
export const projectUrl = (source) => source?.match(/^(https:\/\/[^?#]+?)\/releases\//)?.[1] ?? '';

// HEAD is the public state, the same for every version of the firmware.
const docsUrl = (repo, lang) => `${repo}/blob/HEAD/docs/${lang === 'de' ? 'de' : 'en'}`;

// [text key, address]
export function projectLinks(source, lang) {
  const repo = projectUrl(source);
  if (!repo) return [];
  const docs = docsUrl(repo, lang);
  return [['info_repo', repo], ['info_guide', `${docs}/guide.md`], ['info_features', `${docs}/features.md`], ['info_releases', `${repo}/releases`]];
}

// Empty weights with pictures; '' without a public repository.
export function emptySpoolsUrl(source, lang) {
  const repo = projectUrl(source);
  return repo && `${docsUrl(repo, lang)}/empty-spools.md`;
}
