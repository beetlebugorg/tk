// The walkthrough: show one step at a time. The URL hash keeps the step, so Back and links work.
(function () {
  var d = document;
  var steps = [].slice.call(d.querySelectorAll('.wstep'));
  if (!steps.length) return;
  var ids = steps.map(function (s) { return s.id; });
  var dots = [].slice.call(d.querySelectorAll('.tl a'));
  var sp = d.getElementById('sideprev'), sn = d.getElementById('sidenext');
  var still = matchMedia('(prefers-reduced-motion: reduce)').matches;
  var base = d.title;
  function cur() { var i = ids.indexOf(location.hash.slice(1)); return i < 0 ? 0 : i; }
  function show(i, focus) {
    steps.forEach(function (s, k) { s.hidden = k !== i; });
    dots.forEach(function (a, k) {
      if (k === i) {
        a.setAttribute('aria-current', 'step');
        var bar = a.closest('.tl');
        var ar = a.getBoundingClientRect(), br = bar.getBoundingClientRect();
        bar.scrollTo({ left: bar.scrollLeft + ar.left - br.left - bar.clientWidth / 2 + ar.width / 2, behavior: still || !focus ? 'auto' : 'smooth' });
      } else a.removeAttribute('aria-current');
    });
    sp.hidden = i === 0; sn.hidden = i === ids.length - 1;
    sp.href = '#' + ids[Math.max(0, i - 1)]; sn.href = '#' + ids[Math.min(ids.length - 1, i + 1)];
    var h = steps[i].querySelector('h2');
    d.title = h.textContent + ' · ' + base;
    if (focus) { window.scrollTo(0, 0); h.focus({ preventScroll: true }); }
  }
  addEventListener('hashchange', function () { show(cur(), true); });
  d.addEventListener('keydown', function (e) {
    if (e.altKey || e.ctrlKey || e.metaKey || e.shiftKey) return;
    if (e.target.closest && e.target.closest('input,textarea,select,pre,summary')) return;
    var i = cur();
    if (e.key === 'ArrowRight' && i < ids.length - 1) { location.hash = ids[i + 1]; e.preventDefault(); }
    else if (e.key === 'ArrowLeft' && i > 0) { location.hash = ids[i - 1]; e.preventDefault(); }
  });
  // The platform: guess it, and change it on a click of a download button.
  var ua = navigator.userAgent, plat;
  try { plat = localStorage.getItem('tk-plat'); } catch (e) {}
  if (!plat) plat = /Mac/.test(ua) ? 'macos-arm64' : /Win/.test(ua) ? 'windows-x86_64' : /aarch64|arm64/i.test(ua) ? 'linux-arm64' : 'linux-x86_64';
  function pick(p) {
    plat = p;
    d.querySelectorAll('.dlb[data-plat]').forEach(function (b) { b.classList.toggle('pick', b.dataset.plat === p); });
    d.querySelectorAll('.how').forEach(function (h) { h.hidden = h.dataset.os !== p.split('-')[0]; });
  }
  d.addEventListener('click', function (e) {
    var b = e.target.closest('.dlb[data-plat]');
    if (b) { try { localStorage.setItem('tk-plat', b.dataset.plat); } catch (x) {} pick(b.dataset.plat); }
  });
  pick(plat);
  show(cur(), false);
  if (location.hash) { window.scrollTo(0, 0); addEventListener('load', function () { window.scrollTo(0, 0); }); }
})();
// Hover cards on the dots: on hover and on keyboard focus; Escape and pointer leave close them; a touch opens the step.
(function () {
  var d = document, open = null, t = 0;
  function place(a, tip) {
    var r = a.getBoundingClientRect();
    tip.hidden = false;
    var w = tip.offsetWidth, x = Math.min(Math.max(8, r.left + r.width / 2 - w / 2), innerWidth - w - 8);
    tip.style.left = x + 'px'; tip.style.top = (r.bottom + 8) + 'px';
  }
  function show(a) {
    var tip = d.getElementById(a.getAttribute('aria-describedby'));
    if (!tip) return;
    hide(); open = tip; place(a, tip);
  }
  function hide() { if (open) { open.hidden = true; open = null; } }
  d.querySelectorAll('.tl a').forEach(function (a) {
    a.addEventListener('pointerenter', function (e) { if (e.pointerType !== 'touch') { clearTimeout(t); show(a); } });
    a.addEventListener('pointerleave', function () { t = setTimeout(hide, 200); });
    a.addEventListener('focus', function () { if (a.matches(':focus-visible')) show(a); });
    a.addEventListener('blur', hide);
    a.addEventListener('click', hide);
  });
  d.querySelectorAll('.tip').forEach(function (tip) {
    tip.addEventListener('pointerenter', function () { clearTimeout(t); });
    tip.addEventListener('pointerleave', hide);
  });
  d.addEventListener('keydown', function (e) { if (e.key === 'Escape') hide(); });
  d.querySelector('.tl').addEventListener('scroll', hide);
  addEventListener('scroll', hide, { passive: true });
})();
