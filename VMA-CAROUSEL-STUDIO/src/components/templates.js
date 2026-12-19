/* ============================================================
   VMA Carousel Studio — 12 шаблонов композиции
   Каждая функция возвращает HTML внутреннего контента слайда.
   Текст экранируется; [[слово]] превращается в акцент.
   ============================================================ */

export const TEMPLATES = [
  'cover', 'editorial', 'full-image', 'split', 'comparison', 'step-by-step',
  'quote', 'showcase', 'diagram', 'statistics', 'checklist', 'cta',
];

const ESC = { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' };
export const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ESC[c]);

/** [[акцент]] -> <em class="accent">, перенос строки -> <br> */
export function rich(text) {
  return esc(text)
    .replace(/\[\[(.+?)\]\]/g, '<em class="accent">$1</em>')
    .replace(/\n/g, '<br>');
}

/** Многострочный текст -> массив строк (для списков) */
export function lines(text) {
  return String(text ?? '').split('\n').map((s) => s.trim()).filter(Boolean);
}

/** Нормализация items: строка -> { title } */
export function normItems(slide) {
  const raw = Array.isArray(slide.items) ? slide.items : [];
  return raw.map((it) => (typeof it === 'string' ? { title: it } : it || {}));
}

const pad2 = (n) => String(n).padStart(2, '0');

function eyebrow(slide) {
  return slide.eyebrow ? `<div class="eyebrow">${esc(slide.eyebrow)}</div>` : '';
}

function chips(items) {
  return items
    .map((it) => it.title || it.label || '')
    .filter(Boolean)
    .map((t) => `<span class="chip">${esc(t)}</span>`)
    .join('');
}

function media(src, ctx, alt = '', cls = '') {
  if (!src) return '';
  const url = ctx.assetUrl(src);
  return `<img class="${cls}" src="${esc(url)}" alt="${esc(alt)}" data-src="${esc(src)}">`;
}

const T = {};

/* 1. Cover */
T.cover = (slide, ctx) => {
  const items = normItems(slide);
  const hasMedia = Boolean(slide.image);
  return `
  <div class="tpl t-cover">
    ${hasMedia
      ? `<figure class="cover-media">${media(slide.image, ctx, slide.title, 'bleed')}</figure><div class="cover-shade bleed"></div>`
      : `<div class="cover-decor" aria-hidden="true"></div>`}
    <header class="cover-head">
      ${eyebrow(slide)}
      ${slide.tag ? `<span class="chip">${esc(slide.tag)}</span>` : ''}
    </header>
    <div class="cover-body">
      <h1 class="cover-title">${rich(slide.title)}</h1>
      ${slide.subtitle ? `<p class="cover-subtitle">${rich(slide.subtitle)}</p>` : ''}
    </div>
    <div class="cover-foot">
      <div class="cover-tags">${chips(items)}</div>
      ${slide.swipe ? `<div class="swipe">${esc(slide.swipe)} <span class="swipe-arrow">→</span></div>` : ''}
    </div>
  </div>`;
};

/* 2. Editorial */
T.editorial = (slide, ctx) => `
  <div class="tpl t-editorial">
    <header class="ed-head">
      <span class="num">${esc(slide.num || pad2(ctx.index + 1))}</span>
      ${eyebrow(slide)}
    </header>
    <h2 class="ed-title">${rich(slide.title)}</h2>
    ${slide.subtitle ? `<p class="ed-lead">${rich(slide.subtitle)}</p>` : ''}
    ${slide.body ? `<div class="ed-rule"></div><p class="ed-body">${rich(slide.body)}</p>` : ''}
    ${slide.highlight ? `<div class="ed-highlight">${rich(slide.highlight)}</div>` : ''}
  </div>`;

/* 3. Full Image */
T['full-image'] = (slide, ctx) => `
  <div class="tpl t-fullimage">
    <figure class="fi-media">${media(slide.image, ctx, slide.title, 'bleed')}</figure>
    <div class="fi-shade bleed"></div>
    <header class="fi-head">
      ${eyebrow(slide)}
      ${slide.tag ? `<span class="chip">${esc(slide.tag)}</span>` : ''}
    </header>
    <div class="fi-body">
      <h2 class="fi-title">${rich(slide.title)}</h2>
      ${slide.body ? `<p class="fi-text">${rich(slide.body)}</p>` : ''}
    </div>
  </div>`;

/* 4. Split */
T.split = (slide, ctx) => {
  const pts = lines(slide.points);
  const imgLeft = slide.overrides?.imagePos === 'left';
  return `
  <div class="tpl t-split ${imgLeft ? 'img-left' : ''}">
    <figure class="sp-media">${media(slide.image, ctx, slide.title)}</figure>
    <div class="sp-text">
      ${eyebrow(slide)}
      <h2 class="sp-title">${rich(slide.title)}</h2>
      ${slide.body ? `<p class="sp-body">${rich(slide.body)}</p>` : ''}
      ${pts.length ? `<ul class="sp-points">${pts.map((p) => `<li>${rich(p)}</li>`).join('')}</ul>` : ''}
    </div>
  </div>`;
};

/* 5. Comparison */
T.comparison = (slide, ctx) => {
  const items = normItems(slide);
  const col = (it, cls) => `
    <div class="cmp-col ${cls}">
      ${it.label ? `<div class="cmp-label">${esc(it.label)}</div>` : ''}
      <h3 class="cmp-col-title">${rich(it.title)}</h3>
      <ul class="cmp-list">${lines(it.text).map((l) => `<li>${rich(l.replace(/^[-—•×✓]\s*/, ''))}</li>`).join('')}</ul>
    </div>`;
  return `
  <div class="tpl t-compare">
    <header class="cmp-head">
      ${eyebrow(slide)}
      <h2 class="cmp-title">${rich(slide.title)}</h2>
    </header>
    <div class="cmp-grid">
      ${col(items[0] || {}, 'is-a')}
      ${col(items[1] || {}, 'is-b')}
    </div>
    ${slide.note ? `<p class="cmp-note">${rich(slide.note)}</p>` : ''}
  </div>`;
};

/* 6. Step by Step */
T['step-by-step'] = (slide, ctx) => {
  const items = normItems(slide);
  return `
  <div class="tpl t-steps count-${items.length}">
    <header class="st-head">
      ${eyebrow(slide)}
      <h2 class="st-title">${rich(slide.title)}</h2>
      ${slide.subtitle ? `<p class="st-lead">${rich(slide.subtitle)}</p>` : ''}
    </header>
    <ol class="steps">
      ${items.map((it, i) => `
        <li class="step">
          <span class="step-num">${esc(it.label || pad2(i + 1))}</span>
          <div class="step-body">
            <h3 class="step-title">${rich(it.title)}</h3>
            ${it.text ? `<p class="step-text">${rich(it.text)}</p>` : ''}
          </div>
        </li>`).join('')}
    </ol>
  </div>`;
};

/* 7. Quote */
T.quote = (slide, ctx) => {
  const quote = slide.quote || slide.title || '';
  return `
  <div class="tpl t-quote">
    <div class="quote-mark" aria-hidden="true">“</div>
    <blockquote class="quote-text">${rich(quote)}</blockquote>
    <div class="quote-author">
      ${slide.image
        ? `<img class="quote-avatar" src="${esc(ctx.assetUrl(slide.image))}" alt="${esc(slide.author || '')}" data-src="${esc(slide.image)}">`
        : `<span class="quote-bar" aria-hidden="true"></span>`}
      <div>
        ${slide.author ? `<div class="quote-name">${esc(slide.author)}</div>` : ''}
        ${slide.role ? `<div class="quote-role">${esc(slide.role)}</div>` : ''}
      </div>
    </div>
  </div>`;
};

/* 8. Showcase */
T.showcase = (slide, ctx) => {
  const items = normItems(slide);
  return `
  <div class="tpl t-showcase">
    <header class="sc-head">
      ${eyebrow(slide)}
      <h2 class="sc-title">${rich(slide.title)}</h2>
    </header>
    <figure class="sc-media">${media(slide.image, ctx, slide.title)}</figure>
    <div class="sc-foot">
      ${slide.body ? `<p class="sc-text">${rich(slide.body)}</p>` : '<span></span>'}
      <div class="sc-tags">${chips(items)}</div>
    </div>
  </div>`;
};

/* 9. Diagram */
T.diagram = (slide, ctx) => {
  const items = normItems(slide);
  return `
  <div class="tpl t-diagram">
    <header class="dg-head">
      ${eyebrow(slide)}
      <h2 class="dg-title">${rich(slide.title)}</h2>
    </header>
    <div class="dg-flow">
      ${items.map((it, i) => `
        <div class="dg-node ${i === items.length - 1 ? 'is-result' : ''}">
          <span class="dg-dot" aria-hidden="true"></span>
          <div class="dg-node-body">
            <span class="dg-label">${esc(it.label || `Шаг ${pad2(i + 1)}`)}</span>
            <div class="dg-node-title">${rich(it.title)}</div>
            ${it.text ? `<p class="dg-node-text">${rich(it.text)}</p>` : ''}
          </div>
        </div>
        ${i < items.length - 1 ? '<div class="dg-link" aria-hidden="true"></div>' : ''}`).join('')}
    </div>
  </div>`;
};

/* 10. Statistics */
T.statistics = (slide, ctx) => {
  const items = normItems(slide);
  return `
  <div class="tpl t-stats count-${items.length}">
    <header class="stt-head">
      ${eyebrow(slide)}
      <h2 class="stt-title">${rich(slide.title)}</h2>
    </header>
    <div class="stt-grid">
      ${items.map((it) => `
        <div class="stt-item">
          <div class="stt-value">${esc(it.value || '')}</div>
          ${it.title ? `<div class="stt-label">${rich(it.title)}</div>` : ''}
          ${it.text ? `<p class="stt-text">${rich(it.text)}</p>` : ''}
        </div>`).join('')}
    </div>
    ${slide.note ? `<p class="stt-note">${rich(slide.note)}</p>` : ''}
  </div>`;
};

/* 11. Checklist */
T.checklist = (slide, ctx) => {
  const items = normItems(slide);
  const check = '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="3.2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M4 12.5l5.2 5.2L20 6.8"/></svg>';
  return `
  <div class="tpl t-checklist count-${items.length}">
    <header class="chk-head">
      ${eyebrow(slide)}
      <h2 class="chk-title">${rich(slide.title)}</h2>
    </header>
    <ul class="chk-list">
      ${items.map((it) => `
        <li class="chk-item">
          <span class="chk-box">${check}</span>
          <div>
            <div class="chk-item-title">${rich(it.title)}</div>
            ${it.text ? `<p class="chk-item-text">${rich(it.text)}</p>` : ''}
          </div>
        </li>`).join('')}
    </ul>
    ${slide.note ? `<p class="chk-note">${rich(slide.note)}</p>` : ''}
  </div>`;
};

/* 12. CTA */
T.cta = (slide, ctx) => {
  const cta = slide.cta || {};
  const brand = ctx.brand || {};
  return `
  <div class="tpl t-cta">
    <div class="cta-decor" aria-hidden="true"></div>
    <header class="cta-head">${eyebrow(slide)}</header>
    <div class="cta-body">
      <h2 class="cta-title">${rich(slide.title)}</h2>
      ${slide.subtitle ? `<p class="cta-sub">${rich(slide.subtitle)}</p>` : ''}
      ${cta.text ? `<div class="cta-btn"><span class="cta-btn-text">${esc(cta.text)}</span>${cta.sub ? `<span class="cta-btn-sub">${esc(cta.sub)}</span>` : ''}</div>` : ''}
    </div>
    <div class="cta-foot">
      <span>${esc(brand.name || 'YELLOW CROCO × VMA LAB')}</span>
      ${brand.handle ? `<span>${esc(brand.handle)}</span>` : ''}
    </div>
  </div>`;
};

export function renderTemplate(slide, ctx) {
  const name = TEMPLATES.includes(slide.template) ? slide.template : 'editorial';
  return T[name](slide, ctx);
}
