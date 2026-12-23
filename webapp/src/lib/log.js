// Console log of the device (/api/log): level of a line and what a filter keeps.
const order = { E: 0, W: 1, I: 2, D: 3, V: 4 };

// 'E', 'W', 'I', 'D', 'V', or '' for output that is not a log message (boot text, continuation lines).
export function levelOf(line) {
  const m = /^([EWIDV]) \(\d+\) /.exec(line);
  return m ? m[1] : '';
}

// Lines of at least this importance ('' = all). Lines without a level follow the message before them.
export function keep(lines, min) {
  if (!min) return lines;
  let shown = false;
  return lines.filter((l) => {
    const lv = levelOf(l);
    if (lv) shown = order[lv] <= order[min];
    return shown;
  });
}

// Appends the text of one answer; keeps at most `max` lines. Returns { lines, lost } where lost
// says that the device had already dropped lines the reader was waiting for.
export function append(lines, since, part, max = 4000) {
  const add = part.text ? part.text.replace(/\n$/, '').split('\n') : [];
  const lost = lines.length > 0 && part.first > since;
  const all = lines.concat(lost ? ['…'] : [], add);
  return { lines: all.length > max ? all.slice(all.length - max) : all, lost };
}
