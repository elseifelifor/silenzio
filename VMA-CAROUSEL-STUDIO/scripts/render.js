#!/usr/bin/env node
/* ============================================================
   VMA Carousel Studio — рендеринг слайдов через Playwright
   Использование:
     node scripts/render.js --project demo-yellow-croco
     node scripts/render.js --project demo-yellow-croco --export --draft
     node scripts/render.js --project demo-yellow-croco --export
     node scripts/render.js --project demo-yellow-croco --slide 3 --out previews/test
   ============================================================ */
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { chromium } from 'playwright';
import archiver from 'archiver';
import {
  STUDIO_ROOT, loadTokens, buildSlideDocument, slideFileName,
} from '../src/renderer/build-slide.js';
import { makeContactSheet } from './contact.js';

const readJson = (p, fallback = null) => {
  try { return JSON.parse(fs.readFileSync(p, 'utf8')); } catch { return fallback; }
};

export function projectDir(projectId) {
  return path.join(STUDIO_ROOT, 'projects', projectId);
}

export function loadProject(projectId) {
  const p = path.join(projectDir(projectId), 'project.json');
  if (!fs.existsSync(p)) throw new Error(`Проект не найден: ${p}`);
  const project = readJson(p);
  project.id = project.id || projectId;
  return project;
}

export function loadApprovals(projectId) {
  return readJson(path.join(projectDir(projectId), 'approvals.json'), {});
}

async function waitForSlideReady(page) {
  await page.evaluate(async () => {
    await document.fonts.ready;
    await Promise.all(Array.from(document.images).map((img) => (
      img.complete && img.naturalWidth > 0
        ? Promise.resolve()
        : new Promise((resolve) => {
            img.addEventListener('load', resolve, { once: true });
            img.addEventListener('error', resolve, { once: true });
          })
    )));
    await new Promise((r) => requestAnimationFrame(() => requestAnimationFrame(r)));
  });
}

function buildGalleryHtml({ title, subtitle, files }) {
  const items = files.map((f) => `
      <figure class="card">
        <img src="${encodeURI(path.basename(f))}" alt="">
        <figcaption>${path.basename(f)}</figcaption>
      </figure>`).join('');
  return `<!DOCTYPE html>
<html lang="ru"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>${title}</title>
<style>
  :root { color-scheme: dark; }
  body { margin: 0; background: #0f1115; color: #f4efe4; font-family: 'Segoe UI', Arial, sans-serif; }
  header { padding: 28px 40px; border-bottom: 1px solid rgba(244,239,228,.12); display: flex; justify-content: space-between; align-items: baseline; gap: 20px; flex-wrap: wrap; }
  h1 { font-size: 22px; margin: 0; letter-spacing: -.01em; }
  .sub { color: #9aa1a9; font-family: Consolas, monospace; font-size: 14px; }
  main { display: grid; grid-template-columns: repeat(auto-fill, minmax(280px, 1fr)); gap: 22px; padding: 32px 40px 56px; }
  .card { margin: 0; background: #161a21; border: 1px solid rgba(244,239,228,.08); border-radius: 12px; overflow: hidden; }
  .card img { display: block; width: 100%; height: auto; }
  figcaption { padding: 10px 14px; font-family: Consolas, monospace; font-size: 13px; color: #9aa1a9; }
</style></head>
<body>
<header><h1>${title}</h1><span class="sub">${subtitle}</span></header>
<main>${items}</main>
</body></html>`;
}

function zipDirectory(sourceDir, outFile, entries) {
  return new Promise((resolve, reject) => {
    const output = fs.createWriteStream(outFile);
    const archive = archiver('zip', { zlib: { level: 9 } });
    output.on('close', resolve);
    archive.on('error', reject);
    archive.pipe(output);
    for (const e of entries) archive.file(path.join(sourceDir, e), { name: e });
    archive.finalize();
  });
}

/**
 * Отрендерить проект (или один слайд).
 * exportMode: null (превью) | 'draft' (черновой экспорт) | 'final' (финальный экспорт)
 */
export async function renderProject(opts = {}) {
  const projectId = opts.projectId;
  if (!projectId) throw new Error('Не указан projectId');
  const project = opts.project || loadProject(projectId);
  const tokens = loadTokens();
  const format = opts.format || project.format || '4:5';
  const direction = opts.direction || project.direction || tokens.activeDirection;
  const exportMode = opts.exportMode || null;
  const approvals = loadApprovals(projectId);
  const allSlides = project.slides || [];
  if (!allSlides.length) throw new Error('В проекте нет слайдов');

  const isFinalApproved = approvals?.finalApproved === true || approvals?.stages?.E?.status === 'approved';
  if (exportMode === 'final' && !isFinalApproved) {
    throw new Error('Финальный экспорт запрещён: карусель ещё не утверждена пользователем (этап E). Используйте черновой экспорт (--draft) или согласуйте эталон и всю карусель.');
  }

  let outDir;
  if (opts.outDir) outDir = path.resolve(STUDIO_ROOT, opts.outDir);
  else if (exportMode === 'final') outDir = path.join(STUDIO_ROOT, 'export', projectId);
  else if (exportMode === 'draft') outDir = path.join(STUDIO_ROOT, 'export', projectId, '_draft');
  else outDir = path.join(STUDIO_ROOT, 'previews', projectId, 'draft');

  fs.mkdirSync(outDir, { recursive: true });
  const buildDir = path.join(STUDIO_ROOT, 'previews', '_build', projectId);
  fs.mkdirSync(buildDir, { recursive: true });
  const baseHref = pathToFileURL(STUDIO_ROOT + path.sep).href;

  const indices = opts.slideIndex != null
    ? [Number(opts.slideIndex)]
    : allSlides.map((_, i) => i);
  const total = allSlides.length;
  const draftDefault = exportMode !== 'final' && (project.draft === true || exportMode === 'draft');

  const browser = await chromium.launch();
  const files = [];
  const placeholders = [];
  const missingAssets = [];

  try {
    const page = await browser.newPage({ viewport: { width: 1080, height: 1350 }, deviceScaleFactor: 1 });
    for (const idx of indices) {
      const slide = allSlides[idx];
      if (!slide) continue;
      // Бейдж: явный (варианты арт-дирекшна) > черновик > заглушка
      const flags = [];
      if (opts.badgeText) flags.push(opts.badgeText);
      else if (draftDefault) flags.push('ЧЕРНОВИК');
      const probe = buildSlideDocument(slide, {
        project, tokens, direction, format, index: idx, total, badgeText: '',
      }, baseHref);
      if ((slide.placeholder || probe.isPlaceholderSlide) && exportMode !== 'final' && !flags.join(' ').includes('ЗАГЛУШКА')) {
        flags.push('ЗАГЛУШКА');
      }
      if (slide.placeholder || probe.isPlaceholderSlide) placeholders.push(idx + 1);
      if (probe.missing.length) missingAssets.push({ slide: idx + 1, files: probe.missing });

      const built = buildSlideDocument(slide, {
        project, tokens, direction, format, index: idx, total, badgeText: flags.join(' · '),
      }, baseHref);
      const htmlFile = path.join(buildDir, `${String(idx + 1).padStart(2, '0')}_${slide.template}.html`);
      fs.writeFileSync(htmlFile, built.doc, 'utf8');

      await page.setViewportSize({ width: built.width, height: built.height });
      await page.goto(pathToFileURL(htmlFile).href, { waitUntil: 'load' });
      await waitForSlideReady(page);
      const outFile = path.join(outDir, slideFileName(slide, idx, total));
      await page.locator('#slide').screenshot({ path: outFile, type: 'png' });
      files.push(outFile);
    }
  } finally {
    await browser.close();
  }

  if (exportMode === 'final' && placeholders.length && !opts.allowPlaceholders) {
    throw new Error(`Финальный экспорт остановлен: слайды с заглушками/отсутствующими изображениями: ${placeholders.join(', ')}. Замените заглушки или разрешите явно (--allow-placeholders).`);
  }

  const title = `${project.title || projectId} · ${format} · ${direction}`;
  const subtitle = `${files.length} слайд(ов) · ${exportMode === 'final' ? 'финальный экспорт' : exportMode === 'draft' ? 'черновой экспорт' : 'черновик-превью'}`;
  let contact = null;
  if (opts.contactSheet !== false && files.length > 1) {
    contact = path.join(outDir, 'contact-sheet.png');
    await makeContactSheet({ files, outPath: contact, title, subtitle });
  }
  if (opts.gallery !== false && files.length > 1) {
    fs.writeFileSync(path.join(outDir, 'preview.html'), buildGalleryHtml({ title, subtitle, files }), 'utf8');
  }
  let zip = null;
  if (exportMode) {
    fs.copyFileSync(path.join(projectDir(projectId), 'project.json'), path.join(outDir, 'project.json'));
    zip = path.join(outDir, `${projectId}-${exportMode === 'final' ? 'final' : 'draft'}.zip`);
    await zipDirectory(outDir, zip, files.map((f) => path.basename(f)));
  }
  return {
    projectId, outDir, files, contact, zip, placeholders, missingAssets,
    exportMode, direction, format,
  };
}

/* ---------- CLI ---------- */
function parseArgs(argv) {
  const args = { _: [] };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a.startsWith('--')) {
      const key = a.slice(2);
      const next = argv[i + 1];
      if (next && !next.startsWith('--')) { args[key] = next; i++; } else { args[key] = true; }
    } else args._.push(a);
  }
  return args;
}

async function main() {
  const args = parseArgs(process.argv.slice(2));
  const projectId = args.project || args._[0];
  if (!projectId) {
    console.error('Укажите проект: --project <id>');
    process.exit(1);
  }
  const exportMode = args.export ? (args.draft ? 'draft' : 'final') : null;
  try {
    const res = await renderProject({
      projectId,
      format: args.format,
      direction: args.direction,
      slideIndex: args.slide,
      outDir: args.out,
      exportMode,
      badgeText: typeof args.badge === 'string' ? args.badge : undefined,
      allowPlaceholders: Boolean(args['allow-placeholders']),
      contactSheet: !args['no-contact'],
      gallery: !args['no-gallery'],
    });
    console.log(`Готово: ${res.files.length} слайд(ов) → ${path.relative(STUDIO_ROOT, res.outDir)}`);
    for (const f of res.files) console.log('  PNG:', path.relative(STUDIO_ROOT, f));
    if (res.contact) console.log('  Контактный лист:', path.relative(STUDIO_ROOT, res.contact));
    if (res.zip) console.log('  ZIP:', path.relative(STUDIO_ROOT, res.zip));
    if (res.placeholders.length) console.log('  Внимание: заглушки на слайдах:', res.placeholders.join(', '));
    if (res.missingAssets.length) console.log('  Внимание: не найдены изображения:', JSON.stringify(res.missingAssets));
  } catch (e) {
    console.error('Ошибка рендеринга:', e.message);
    process.exit(1);
  }
}

if (import.meta.url === pathToFileURL(process.argv[1]).href) {
  main();
}
