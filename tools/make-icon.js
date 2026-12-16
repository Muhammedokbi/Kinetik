// PNG dosyalarından Windows .ico üretir (PNG gömülü ICO, Windows Vista+).
// Kullanım: node tools/make-icon.js <çıktı.ico> <16.png> <32.png> ...
'use strict';
const fs = require('node:fs');
const [out, ...pngs] = process.argv.slice(2);
const images = pngs.map(p => {
  const buf = fs.readFileSync(p);
  if (buf.readUInt32BE(0) !== 0x89504e47) throw new Error(`${p} PNG değil`);
  return { buf, w: buf.readUInt32BE(16), h: buf.readUInt32BE(20) };
});
const header = Buffer.alloc(6 + 16 * images.length);
header.writeUInt16LE(0, 0); header.writeUInt16LE(1, 2); header.writeUInt16LE(images.length, 4);
let offset = header.length;
images.forEach((img, i) => {
  const e = 6 + 16 * i;
  header.writeUInt8(img.w >= 256 ? 0 : img.w, e);
  header.writeUInt8(img.h >= 256 ? 0 : img.h, e + 1);
  header.writeUInt16LE(1, e + 4);   // renk düzlemi
  header.writeUInt16LE(32, e + 6);  // bit derinliği
  header.writeUInt32LE(img.buf.length, e + 8);
  header.writeUInt32LE(offset, e + 12);
  offset += img.buf.length;
});
fs.writeFileSync(out, Buffer.concat([header, ...images.map(i => i.buf)]));
console.log(`${out}: ${images.map(i => i.w).join(', ')} px`);
