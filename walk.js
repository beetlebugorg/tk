// The walkthrough: one step at a time. The URL hash keeps the step, so Back and links work.
// The timeline sticks under the top bar; drag on it to scrub, release to open.
(function () {
  var d = document;
  var steps = [].slice.call(d.querySelectorAll('.wstep'));
  if (!steps.length) return;
  // Keep the ids out of the way of the native anchor jump; the hash still names the step.
  var ids = steps.map(function (s) { var id = s.id; s.dataset.step = id; s.removeAttribute('id'); return id; });
  var bar = d.querySelector('.tl');
  var dots = [].slice.call(bar.querySelectorAll('a'));
  var sp = d.getElementById('sideprev'), sn = d.getElementById('sidenext');
  var still = matchMedia('(prefers-reduced-motion: reduce)').matches;
  var base = d.title;
  var hdr = d.querySelector('.top');
  function sizeHdr() { d.documentElement.style.setProperty('--hdr', hdr.offsetHeight + 'px'); }
  sizeHdr(); addEventListener('resize', sizeHdr);
  if (window.ResizeObserver) new ResizeObserver(sizeHdr).observe(hdr);
  var names = dots.map(function (a) { var t = d.getElementById(a.getAttribute('aria-describedby')); return t ? t.querySelector('.tt').textContent : ''; });
  function cur() { var i = ids.indexOf(location.hash.slice(1)); return i < 0 ? 0 : i; }
  function center(a, smooth) {
    var ar = a.getBoundingClientRect(), br = bar.getBoundingClientRect();
    bar.scrollTo({ left: bar.scrollLeft + ar.left - br.left - bar.clientWidth / 2 + ar.width / 2, behavior: smooth && !still ? 'smooth' : 'auto' });
  }
  function side(b, i, arrow) {
    b.href = '#' + ids[i];
    var t = arrow === '→' ? '→ ' + names[i] : '← ' + names[i];
    b.querySelector('.lab').textContent = t; b.setAttribute('aria-label', (arrow === '→' ? 'Next step: ' : 'Previous step: ') + names[i]);
  }
  function show(i, moved) {
    steps.forEach(function (s, k) { s.hidden = k !== i; });
    dots.forEach(function (a, k) { if (k === i) a.setAttribute('aria-current', 'step'); else a.removeAttribute('aria-current'); });
    center(dots[i], moved);
    sp.hidden = i === 0; sn.hidden = i === ids.length - 1;
    if (i > 0) side(sp, i - 1, '←');
    if (i < ids.length - 1) side(sn, i + 1, '→');
    var h = steps[i].querySelector('h2');
    d.title = h.textContent + ' · ' + base;
    if (moved) {
      var top = h.getBoundingClientRect().top + scrollY - bar.getBoundingClientRect().bottom - 12;
      if (scrollY > top) window.scrollTo(0, Math.max(0, top));
      h.focus({ preventScroll: true });
    }
  }
  function go(i) { i = Math.max(0, Math.min(ids.length - 1, i)); if (i !== cur()) location.hash = ids[i]; }
  addEventListener('hashchange', function () { hide(); show(cur(), true); });
  d.addEventListener('keydown', function (e) {
    if (e.altKey || e.ctrlKey || e.metaKey || e.shiftKey) return;
    if (e.target.closest && e.target.closest('input,textarea,select,pre,summary,button')) return;
    var i = cur();
    if (e.key === 'ArrowRight') go(i + 1);
    else if (e.key === 'ArrowLeft') go(i - 1);
    else if (e.key === 'Home' && e.target.closest && e.target.closest('.tl')) go(0);
    else if (e.key === 'End' && e.target.closest && e.target.closest('.tl')) go(ids.length - 1);
    else if (e.key === 'Escape') { hide(); return; }
    else return;
    e.preventDefault();
  });

  // Hover cards: on hover and on keyboard focus; Escape and pointer leave close them.
  var open = null, t = 0;
  function showTip(a) {
    var tip = d.getElementById(a.getAttribute('aria-describedby'));
    if (!tip || open === tip) return;
    hide(); open = tip; tip.hidden = false;
    var r = a.getBoundingClientRect(), w = tip.offsetWidth;
    tip.style.left = Math.min(Math.max(8, r.left + r.width / 2 - w / 2), innerWidth - w - 8) + 'px';
    tip.style.top = (r.bottom + 8) + 'px';
  }
  function hide() { if (open) { open.hidden = true; open = null; } }
  dots.forEach(function (a) {
    a.addEventListener('pointerenter', function (e) { if (e.pointerType !== 'touch' && !drag) { clearTimeout(t); showTip(a); } });
    a.addEventListener('pointerleave', function () { if (!drag) t = setTimeout(hide, 200); });
    a.addEventListener('focus', function () { if (a.matches(':focus-visible')) showTip(a); });
    a.addEventListener('blur', hide);
  });
  d.querySelectorAll('.tip').forEach(function (tip) {
    tip.addEventListener('pointerenter', function () { clearTimeout(t); });
    tip.addEventListener('pointerleave', hide);
  });
  addEventListener('scroll', function () { if (!drag) hide(); }, { passive: true });

  // Drag to scrub.
  var drag = null;
  function dotAt(x) {
    var best = 0, bd = 1e9;
    dots.forEach(function (a, k) { var r = a.getBoundingClientRect(), c = Math.abs(r.left + r.width / 2 - x); if (c < bd) { bd = c; best = k; } });
    return best;
  }
  var ol = bar.querySelector('ol');
  ol.addEventListener('pointerdown', function (e) {
    if (e.button !== 0) return;
    drag = { x: e.clientX, moved: false, i: dotAt(e.clientX), id: e.pointerId };
  });
  ol.addEventListener('pointermove', function (e) {
    if (!drag || e.pointerId !== drag.id) return;
    if (!drag.moved && Math.abs(e.clientX - drag.x) < 6) return;
    if (!drag.moved) { drag.moved = true; try { ol.setPointerCapture(e.pointerId); } catch (x) {} ol.classList.add('scrub'); }
    var br = bar.getBoundingClientRect();
    if (e.clientX < br.left + 30) bar.scrollLeft -= 12; else if (e.clientX > br.right - 30) bar.scrollLeft += 12;
    var i = dotAt(e.clientX);
    drag.i = i;
    dots.forEach(function (a, k) { a.classList.toggle('under', k === i); });
    open = null; d.querySelectorAll('.tip').forEach(function (x) { x.hidden = true; });
    showTip(dots[i]);
    e.preventDefault();
  });
  function end(e) {
    if (!drag) return;
    var dr = drag; drag = null;
    ol.classList.remove('scrub');
    dots.forEach(function (a) { a.classList.remove('under'); });
    if (dr.moved) { hide(); go(dr.i); }
  }
  ol.addEventListener('pointerup', end);
  ol.addEventListener('pointercancel', function () { drag = null; ol.classList.remove('scrub'); hide(); });
  ol.addEventListener('click', function (e) { if (ol.dataset.justDragged) { e.preventDefault(); delete ol.dataset.justDragged; } }, true);
  ol.addEventListener('pointerup', function () { }, true);
  ol.addEventListener('lostpointercapture', function () { ol.dataset.justDragged = '1'; setTimeout(function () { delete ol.dataset.justDragged; }, 50); });

  // The platform: guess it, and change it on a click of a download button.
  var ua = navigator.userAgent, plat;
  try { plat = localStorage.getItem('tk-plat'); } catch (e) {}
  if (!plat) plat = /Mac/.test(ua) ? 'macos-arm64' : /Win/.test(ua) ? 'windows-x86_64' : /aarch64|arm64/i.test(ua) ? 'linux-arm64' : 'linux-x86_64';
  function pick(p) {
    d.querySelectorAll('.dlb[data-plat]').forEach(function (b) { b.classList.toggle('pick', b.dataset.plat === p); });
    d.querySelectorAll('.how').forEach(function (h) { h.hidden = h.dataset.os !== p.split('-')[0]; });
  }
  d.addEventListener('click', function (e) {
    var b = e.target.closest('.dlb[data-plat]');
    if (b) { try { localStorage.setItem('tk-plat', b.dataset.plat); } catch (x) {} pick(b.dataset.plat); }
  });
  pick(plat);
  show(cur(), false);
  window.scrollTo(0, 0);
  addEventListener('load', function () { window.scrollTo(0, 0); center(dots[cur()], false); });
})();
