// Shares the light/dark choice with the main docs site.
(function () {
  var root = document.documentElement;
  function stored() {
    try { return localStorage.getItem('starlight-theme') || ''; } catch (e) { return ''; }
  }
  function apply() {
    var theme = stored() || (matchMedia('(prefers-color-scheme: light)').matches ? 'light' : 'dark');
    root.classList.toggle('dark-mode', theme === 'dark');
    root.classList.toggle('light-mode', theme !== 'dark');
  }
  apply();
  if (window.DoxygenAwesomeFragmentCopyButton) DoxygenAwesomeFragmentCopyButton.init();
  if (window.DoxygenAwesomeParagraphLink) DoxygenAwesomeParagraphLink.init();
  document.addEventListener('DOMContentLoaded', function () {
    var toggle = document.querySelector('[data-mb-theme]');
    if (toggle) toggle.addEventListener('click', function () {
      try { localStorage.setItem('starlight-theme', root.classList.contains('dark-mode') ? 'light' : 'dark'); } catch (e) {}
      apply();
    });
    var sw = document.querySelector('[data-mb-switcher]');
    if (sw) sw.addEventListener('change', function () {
      try {
        var nextUrl = new URL(sw.value, window.location.href);
        if (nextUrl.protocol === 'http:' || nextUrl.protocol === 'https:') {
          location.href = nextUrl.href;
        }
      } catch (e) {}
    });
  });
})();
