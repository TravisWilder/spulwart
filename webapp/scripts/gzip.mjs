// dist/index.html and ../THIRD-PARTY.txt (license notices, from docker/run.sh licenses)
// -> firmware/main/web/*.gz, without a timestamp so that the firmware build stays reproducible.
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { gzipSync, constants } from 'node:zlib';

mkdirSync('../firmware/main/web', { recursive: true });   // missing in a fresh clone
for (const [from, to] of [['dist/index.html', 'index.html.gz'], ['../THIRD-PARTY.txt', 'licenses.txt.gz']]) {
  const data = readFileSync(from);
  const gz = gzipSync(data, { level: constants.Z_BEST_COMPRESSION });
  writeFileSync(`../firmware/main/web/${to}`, gz);
  console.log(`${from} ${data.length} bytes, gzip ${gz.length} bytes`);
}
