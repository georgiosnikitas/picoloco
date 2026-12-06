// Runs before the stylesheet loads, so a reload in Latte never paints
// Macchiato first: puts data-theme="latte" on <html> when this browser stored
// Latte. The key and the value repeat theme.mjs's. A classic script, since
// module scripts run after the first paint and the page's policy forbids an
// inline one; app.mjs keeps data-theme in step from then on.
(function () {
  "use strict";
  try {
    if (localStorage.getItem("picoloco_catppuccin_theme") === "latte") {
      document.documentElement.setAttribute("data-theme", "latte");
    }
  } catch (error) {
    // No storage, or a storage that throws: Macchiato.
  }
})();
