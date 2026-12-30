#!/usr/bin/env node
// Turns web/ into the files the controller serves from its filesystem (data/):
// minified, named by content so browsers can cache them, and gzipped.

const fs = require('fs');
const path = require('path');
const zlib = require('zlib');
const crypto = require('crypto');
const { minify: minifyHTML } = require('html-minifier-terser');
const { minify: minifyJS } = require('terser');
const CleanCSS = require('clean-css');

const WEB_DIR = path.join(__dirname, 'web');
const OUTPUT_DIR = path.join(__dirname, 'data');
const read = name => fs.readFileSync(path.join(WEB_DIR, name), 'utf-8');

async function main() {
  const css = new CleanCSS({ level: 1 }).minify(read('style.css'));
  if (css.errors.length) throw new Error(`style.css: ${css.errors.join(', ')}`);

  // Indentation inside template strings is only there to keep the source readable
  const source = read('app.js').replace(/\n\s+/g, '\n');
  const js = await minifyJS(source, { compress: { passes: 2 }, mangle: { toplevel: true } });

  const files = { 'style.css': css.styles, 'app.js': js.code };

  let html = read('index.html');
  for (const [name, content] of Object.entries(files)) {
    const version = crypto.createHash('sha256').update(content).digest('hex').slice(0, 8);
    if (!html.includes(`"/${name}"`)) throw new Error(`index.html doesn't use /${name}`);
    html = html.replace(`"/${name}"`, `"/${name}?v=${version}"`);
  }
  files['index.html'] = await minifyHTML(html, {
    collapseWhitespace: true,
    removeComments: true,
    removeAttributeQuotes: true,
    minifyJS: { mangle: false }
  });

  // Start clean, so nothing left over from an earlier build ends up in the image
  fs.rmSync(OUTPUT_DIR, { recursive: true, force: true });
  fs.mkdirSync(OUTPUT_DIR);

  const row = (name, a, b, c) => console.log(name.padEnd(12), ...[a, b, c].map(n => String(n).padStart(10)));
  row('File', 'Source', 'Minified', 'Gzipped');
  const totals = [0, 0, 0];
  for (const name of ['index.html', 'style.css', 'app.js']) {
    const packed = zlib.gzipSync(files[name], { level: 9 });
    fs.writeFileSync(path.join(OUTPUT_DIR, `${name}.gz`), packed);
    const sizes = [Buffer.byteLength(read(name)), Buffer.byteLength(files[name]), packed.length];
    sizes.forEach((size, i) => totals[i] += size);
    row(name, ...sizes);
  }
  row('Total', ...totals);
}

main().catch(error => {
  console.error(`Building the web files failed: ${error.message}`);
  process.exit(1);
});
