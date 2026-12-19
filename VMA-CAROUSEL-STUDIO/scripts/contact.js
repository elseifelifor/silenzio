/* Контактный лист всех слайдов (Sharp + SVG-подписи) */
import path from 'node:path';
import fs from 'node:fs';
import sharp from 'sharp';

const escXml = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&apos;' }[c]));

export async function makeContactSheet({ files, outPath, title = '', subtitle = '', cols = 4, thumbW = 360 }) {
  if (!files.length) throw new Error('Нет файлов для контактного листа');
  const first = await sharp(files[0]).metadata();
  const ratio = first.height / first.width;
  const cellH = Math.round(thumbW * ratio);
  const gap = 22;
  const pad = 36;
  const header = title ? 104 : 24;
  const rows = Math.ceil(files.length / cols);
  const W = pad * 2 + cols * thumbW + (cols - 1) * gap;
  const H = header + rows * cellH + (rows - 1) * gap + pad;

  const composites = [];
  for (let i = 0; i < files.length; i++) {
    const col = i % cols;
    const row = Math.floor(i / cols);
    const left = pad + col * (thumbW + gap);
    const top = header + row * (cellH + gap);
    const buf = await sharp(files[i]).resize(thumbW, cellH, { fit: 'cover' }).png().toBuffer();
    composites.push({ input: buf, left, top });
  }

  if (title) {
    const svg = `<svg xmlns="http://www.w3.org/2000/svg" width="${W}" height="${header}">
      <rect width="${W}" height="${header}" fill="#121419"/>
      <rect x="${pad}" y="34" width="26" height="6" fill="#F0BE4A"/>
      <text x="${pad + 42}" y="46" font-family="Segoe UI, Arial, sans-serif" font-size="30" font-weight="700" fill="#F4EFE4">${escXml(title)}</text>
      ${subtitle ? `<text x="${W - pad}" y="46" text-anchor="end" font-family="Consolas, monospace" font-size="18" fill="#9AA1A9">${escXml(subtitle)}</text>` : ''}
    </svg>`;
    composites.unshift({ input: Buffer.from(svg), left: 0, top: 0 });
  }

  fs.mkdirSync(path.dirname(outPath), { recursive: true });
  await sharp({ create: { width: W, height: H, channels: 3, background: { r: 18, g: 20, b: 25 } } })
    .composite(composites)
    .png()
    .toFile(outPath);
  return outPath;
}
