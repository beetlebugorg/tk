// tp.js: the scheme switch of a pair. It decodes the new picture, then swaps the src of the one After img.
document.addEventListener('change', function (e) {
  var r = e.target; if (!r.matches || !r.matches('.tpsc input')) return;
  var li = r.closest('li'), im = li.querySelector('.tpa img'), v = r.value;
  var src = im.dataset[v]; if (!src) return;
  var dm = im.dataset[v + 'd'].split('x'), w = im.dataset[v + 'w'], t = new Image();
  t.srcset = src + ' 2x'; t.src = src;
  (t.decode ? t.decode() : Promise.resolve()).catch(function () { }).then(function () {
    if (!r.checked) return;
    im.srcset = src + ' 2x'; im.src = src; im.width = +dm[0]; im.height = +dm[1]; im.style.width = w;
    im.alt = im.alt.replace(/^After[^:]*/, 'After, ' + r.parentNode.textContent.trim().toLowerCase());
  });
});
