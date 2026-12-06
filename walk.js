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
  var hdr = d.querySelector('.bb-top');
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
  // The preview rail: pair 1 of the step (or its example picture, or a note), stacked Before over After.
  var pvd = JSON.parse((d.getElementById('pvdata') || { textContent: '{}' }).textContent);
  var rail = d.querySelector('.rail .pv');
  var tlbar = d.querySelector('.tl');
  function sizeTl() { d.documentElement.style.setProperty('--tlh', tlbar.offsetHeight + 'px'); }
  sizeTl(); if (window.ResizeObserver) new ResizeObserver(sizeTl).observe(tlbar);
  var loaded = {};
  function pre(f) { if (f && !loaded[f]) { var im = new Image(); im.src = 'img/' + f; loaded[f] = im; } }
  function preload(i) { [i - 1, i + 1].forEach(function (k) { var st = pvd[ids[k]]; if (!st) return; if (st.ps) { pre(st.ps[0].b); pre(st.ps[0].a); } else pre(st.a); }); }
  // The rail has a fixed geometry: it is measured on resize only, never per step.
  var aside = d.querySelector('.rail'), tlkey = d.querySelector('.tlkey');
  function sizeRail() {
    if (!rail) return;
    if (getComputedStyle(aside).display === 'none') return;
    var ar = aside.getBoundingClientRect(), kb = tlkey.getBoundingClientRect().bottom + scrollY;
    var top = Math.round(Math.max(kb, hdr.offsetHeight + tlbar.offsetHeight) + 8);
    var max = 56 * parseFloat(getComputedStyle(d.documentElement).fontSize);
    var s = rail.style;
    s.top = top + 'px'; s.left = Math.round(ar.left) + 'px'; s.width = Math.round(ar.width) + 'px';
    s.height = Math.round(Math.min(innerHeight - top - 16, max)) + 'px';
  }
  sizeRail(); addEventListener('resize', sizeRail); addEventListener('load', sizeRail);
  var ver = 0;
  function srcOf(f, dd) { var u = 'img/' + f; return { src: u, srcset: dd > 1 && !/\.svg$/.test(f) ? u + ' ' + dd + 'x' : '' }; }
  function railShow(i, k) {
    if (!rail) return;
    var st = pvd[ids[i]]; if (!st) return;
    var v = ++ver, jobs = [], q = function (sel) { return rail.querySelector(sel); };
    var p = st.kind === 'pair' ? st.ps[k || 0] : null;
    var want = [];
    if (p) { want.push([q('.pvb img'), p.b, p.d, 'Before: ' + p.cap], [q('.pva img'), p.a, p.d, 'After: ' + p.cap]); }
    else if (st.kind === 'one') want.push([q('.pvw img'), st.a, st.d, st.cap]);
    want.forEach(function (w) {
      var t = new Image(), s = srcOf(w[1], w[2]);
      if (s.srcset) t.srcset = s.srcset; t.src = s.src;
      jobs.push((t.decode ? t.decode() : Promise.resolve()).catch(function () { }).then(function () { return [w, s]; }));
    });
    Promise.all(jobs).then(function (done) {
      if (v !== ver) return;
      done.forEach(function (x) { var im = x[0][0]; im.srcset = x[1].srcset; im.src = x[1].src; im.alt = x[0][3]; });
      rail.dataset.kind = st.kind;
      q('.pvh').textContent = st.head;
      q('.pvcap').textContent = p ? p.cap : st.kind === 'one' ? st.cap : '';
      q('.pvmsg p').textContent = st.kind === 'none' ? st.cap : '';
      q('.pvnote').textContent = p ? 'After: from the build before the review fixes.' : '';
      if (st.kind === 'one') q('.pvw .pvl').textContent = st.lab;
    });
  }
  d.addEventListener('click', function (e) {
    var bt = e.target.closest && e.target.closest('.pvbtn'); if (!bt) return;
    railShow(ids.indexOf(bt.dataset.pv), +bt.dataset.k);
  });
  function show(i, moved) {
    railShow(i, 0); preload(i);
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
    if (e.target.closest && e.target.closest('input,textarea,select,[contenteditable]')) return;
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
    if (drag.pv !== i) { drag.pv = i; railShow(i, 0); }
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
