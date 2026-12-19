/* ============================================================
   VMA Carousel Studio — сборка HTML слайда и документа
   ============================================================ */
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { esc, renderTemplate, TEMPLATES } from '../components/templates.js';

export const STUDIO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');

export const FORMAT_CLASS = { '4:5': 'format-4x5', '1:1': 'format-1x1', '9:16': 'format-9x16' };

export function loadTokens() {
  return JSON.parse(fs.readFileSync(path.join(STUDIO_ROOT, 'design-tokens.json'), 'utf8'));
}

export function resolveDirection(tokens, directionId) {
  const id = directionId || tokens.activeDirection || 'editorial-dark';
  const dir = tokens.directions[id];
  if (!dir) throw new Error(`Неизвестное визуальное направление: ${id}`);
  return { id, ...dir };
}

export function resolveFormat(tokens, formatKey) {
  const key = formatKey || '4:5';
  const fmt = tokens.formats[key];
  if (!fmt) throw new Error(`Неизвестный формат: ${key}`);
  return { key, ...fmt };
}

/** CSS-переменные токенов для конкретного направления и формата */
export function buildTokenCss(tokens, directionId, formatKey) {
  const dir = resolveDirection(tokens, directionId);
  const fmt = resolveFormat(tokens, formatKey);
  const c = dir.colors;
  const t = dir.type;
  const adj = t.sizeAdjust || {};
  const fs = (name, adjName = name) => `${Math.round(fmt[name] * (adj[adjName] ?? 1))}px`;
  const radiusFactor = formatKey === '1:1' ? 0.9 : formatKey === '9:16' ? 1.15 : 1;
  const vars = {
    '--bg': c.bg,
    '--bg2': c.bg2,
    '--surface': c.surface,
    '--surface2': c.surface2,
    '--ink': c.ink,
    '--muted': c.muted,
    '--accent': c.accent,
    '--accent2': c.accent2,
    '--accent-ink': c.accentInk,
    '--line': c.line,
    '--glow': c.glow,
    '--font-display': dir.fonts.display,
    '--font-body': dir.fonts.body,
    '--font-mono': dir.fonts.mono,
    '--fw-display': String(t.displayWeight),
    '--display-italic': t.displayItalic ? 'italic' : 'normal',
    '--title-tracking': t.titleTracking,
    '--title-transform': t.titleTransform,
    '--eyebrow-tracking': t.eyebrowTracking,
    '--radius': `${Math.round(parseFloat(t.radius) * radiusFactor)}px`,
    '--radius-lg': `${Math.round(parseFloat(t.radiusLg) * radiusFactor)}px`,
    '--fs-display': fs('display'),
    '--fs-h1': fs('h1'),
    '--fs-h2': fs('h2'),
    '--fs-h3': fs('h3'),
    '--fs-lead': fs('lead'),
    '--fs-body': fs('body'),
    '--fs-small': fs('small'),
    '--fs-label': fs('label'),
    '--fs-stat': fs('stat'),
    '--fs-quote': fs('quote'),
  };
  return `.slide{${Object.entries(vars).map(([k, v]) => `${k}:${v}`).join(';')}}`;
}

/** Инлайн-переопределения из редактора (размеры текста, отступы, смещение) */
export function buildOverrideCss(slide, tokens, directionId, formatKey) {
  const o = slide.overrides || {};
  const fmt = resolveFormat(tokens, formatKey);
  const dir = resolveDirection(tokens, directionId);
  const adj = dir.type.sizeAdjust || {};
  const ts = Number(o.titleScale ?? 1);
  const bs = Number(o.bodyScale ?? 1);
  const gs = Number(o.gapScale ?? 1);
  const parts = [];
  const scaled = (name, adjName, k) => `${Math.round(fmt[name] * (adj[adjName] ?? 1) * k)}px`;
  if (ts !== 1) {
    parts.push(`--fs-display:${scaled('display', 'display', ts)}`);
    parts.push(`--fs-h1:${scaled('h1', 'h1', ts)}`);
    parts.push(`--fs-h2:${scaled('h2', 'h2', ts)}`);
    parts.push(`--fs-h3:${scaled('h3', 'h3', ts)}`);
    parts.push(`--fs-quote:${scaled('quote', 'quote', ts)}`);
    parts.push(`--fs-stat:${scaled('stat', 'stat', ts)}`);
  }
  if (bs !== 1) {
    parts.push(`--fs-lead:${scaled('lead', 'lead', bs)}`);
    parts.push(`--fs-body:${scaled('body', 'body', bs)}`);
    parts.push(`--fs-small:${scaled('small', 'small', bs)}`);
  }
  if (gs !== 1) parts.push(`--gap:${Math.round(fmt.gap * gs)}px`);
  return parts.join(';');
}

/** Проверка существования файла ассета относительно корня студии */
export function assetExists(src) {
  if (!src || /^(https?:|data:)/.test(src)) return true;
  const p = path.join(STUDIO_ROOT, src.replace(/^\/+/, ''));
  return fs.existsSync(p) && fs.statSync(p).isFile();
}

export function makeAssetUrl(src, missing) {
  if (!src) return '';
  if (/^(https?:|data:)/.test(src)) return src;
  if (missing) return 'assets/placeholders/missing.svg';
  return encodeURI(src.replace(/\\/g, '/').replace(/^\/+/, ''));
}

export function pageLabel(slide, index, total) {
  if (slide.label) return slide.label;
  return `${String(index + 1).padStart(2, '0')} / ${String(total).padStart(2, '0')}`;
}

export function slideFileName(slide, index, total) {
  const n = String(index + 1).padStart(2, '0');
  const kind = slide.template === 'cover' ? 'cover' : slide.template === 'cta' ? 'cta' : 'slide';
  return `${n}_${kind}.png`;
}

/** HTML одного слайда (корневой элемент #slide) */
export function buildSlideHtml(slide, ctx) {
  const { project, tokens, direction, format, index, total, draft, badgeText } = ctx;
  const fmtKey = format || project.format || '4:5';
  const dirId = direction || project.direction || tokens.activeDirection;
  const fmtClass = FORMAT_CLASS[fmtKey];
  const missing = [];
  const assetUrl = (src) => {
    const ok = assetExists(src);
    if (!ok) missing.push(src);
    return makeAssetUrl(src, !ok);
  };
  const brand = project.brand || {};
  const brandName = brand.name || 'YELLOW CROCO × VMA LAB';
  const brandHtml = esc(brandName).replace('×', '<i>×</i>');
  const tplCtx = { assetUrl, index, total, brand, project, missing };
  const body = renderTemplate(slide, tplCtx);
  const showFooter = slide.template !== 'cta';
  const footer = showFooter
    ? `<footer class="slide-footer"><span class="brand">${brandHtml}</span><span class="page">${esc(pageLabel(slide, index, total))}</span></footer>`
    : '';
  const overrideCss = buildOverrideCss(slide, tokens, dirId, fmtKey);
  const o = slide.overrides || {};
  const innerTransform = (o.offsetX || o.offsetY)
    ? `transform:translate(${Number(o.offsetX) || 0}px, ${Number(o.offsetY) || 0}px)`
    : '';
  const badge = badgeText ? `<div class="draft-badge">${esc(badgeText)}</div>` : '';
  const isPlaceholderSlide = Boolean(slide.placeholder || (slide.image && missing.length));
  return {
    html: `<div class="slide ${fmtClass} dir-${dirId} tpl-${slide.template} ${isPlaceholderSlide ? 'is-placeholder' : ''}" id="slide" data-template="${esc(slide.template)}" data-index="${index}" data-format="${esc(fmtKey)}" style="${overrideCss}">
  <div class="grain" aria-hidden="true"></div>
  <div class="slide-inner" style="${innerTransform}">
    ${body}
    ${footer}
  </div>
  ${badge}
</div>`,
    missing,
    isPlaceholderSlide,
    width: tokens.formats[fmtKey].w,
    height: tokens.formats[fmtKey].h,
  };
}

/** Полный HTML-документ для Playwright / iframe */
export function buildSlideDocument(slide, ctx, baseHref) {
  const built = buildSlideHtml(slide, ctx);
  const fmtKey = ctx.format || ctx.project.format || '4:5';
  const dirId = ctx.direction || ctx.project.direction || ctx.tokens.activeDirection;
  const tokenCss = buildTokenCss(ctx.tokens, dirId, fmtKey);
  const html = `<!DOCTYPE html>
<html lang="ru">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<base href="${baseHref}">
<link rel="stylesheet" href="src/styles/fonts.css">
<link rel="stylesheet" href="src/styles/base.css">
<link rel="stylesheet" href="src/styles/templates.css">
<style>${tokenCss}</style>
</head>
<body class="render-body">
${built.html}
</body>
</html>`;
  return { ...built, doc: html };
}

export { TEMPLATES };
