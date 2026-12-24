// Links to the public repository for the page "Info" (tests/project.test.mjs).

// The repository comes from the built-in update source, https://…/releases/latest/download/update.json,
// so that its address stands in one place only. '' = that source does not belong to a repository.
export const projectUrl = (source) => source?.match(/^(https:\/\/[^?#]+?)\/releases\//)?.[1] ?? '';

// [text key, address]; HEAD is the state of the latest release.
export function projectLinks(source, lang) {
  const repo = projectUrl(source);
  if (!repo) return [];
  const docs = `${repo}/blob/HEAD/docs/${lang === 'de' ? 'de' : 'en'}`;
  return [['info_repo', repo], ['info_guide', `${docs}/guide.md`], ['info_features', `${docs}/features.md`], ['info_releases', `${repo}/releases`]];
}
