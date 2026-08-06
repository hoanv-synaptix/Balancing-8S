const path = require('path');
const { pathToFileURL } = require('url');
const { execFileSync } = require('child_process');
const fs = require('fs');

const uiDir = __dirname;
const outDir = path.join(uiDir, 'dwin-export');
fs.mkdirSync(outDir, { recursive: true });

const indexUri = pathToFileURL(path.join(uiDir, 'index.html')).href;
const screens = [
  ['overview', '01-overview.png'],
  ['voltage', '02-voltage.png'],
  ['temp', '03-temperature.png'],
  ['resistance', '04-resistance.png'],
  ['settings', '05-settings.png'],
];

for (const [screen, file] of screens) {
  const url = `${indexUri}?dwinExport=1&dwinStatic=1&screen=${screen}`;
  const outFile = path.join(outDir, file);
  execFileSync('npx.cmd', [
    '--yes', 'playwright', 'screenshot',
    '--viewport-size=480,272',
    '--wait-for-selector=#dwinCanvas',
    '--wait-for-timeout=1000',
    url,
    outFile,
  ], { stdio: 'inherit' });
  console.log(`exported ${file}`);
}
