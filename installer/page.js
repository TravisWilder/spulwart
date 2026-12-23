// Language, version and the two ways of the install page. The installation itself is done by esp-web-tools/.
const titles = { en: "Install Spulwart", de: "Spulwart installieren" };

function setLanguage(lang) {
  document.documentElement.lang = lang;
  document.title = titles[lang];
  for (const b of document.querySelectorAll("nav button")) b.setAttribute("aria-pressed", String(b.dataset.lang === lang));
}

for (const b of document.querySelectorAll("nav button")) b.addEventListener("click", () => setLanguage(b.dataset.lang));
setLanguage(navigator.language.toLowerCase().startsWith("de") ? "de" : "en");

// manifest.json (first installation) always erases the device. For update.json the dialog would ask whether
// to erase; an update never does, so the question is answered here. If a later version of ESP Web Tools
// has no _startInstall, the question appears, with the box not ticked.
new MutationObserver((changes) => {
  for (const node of changes.flatMap((c) => [...c.addedNodes])) {
    if (node.localName !== "ewt-install-dialog" || node.manifestPath !== "update.json") continue;
    new MutationObserver(() => {
      if (node.getAttribute("state") === "ASK_ERASE") node._startInstall?.(false);
    }).observe(node, { attributes: true, attributeFilter: ["state"] });
  }
}).observe(document.body, { childList: true });

customElements.whenDefined("esp-web-install-button").then(() => {
  const { isSupported, isAllowed } = customElements.get("esp-web-install-button");
  if (isSupported && isAllowed) return;
  for (const e of document.querySelectorAll(isAllowed ? ".unsupported" : ".not-allowed")) e.hidden = false;
  for (const e of document.querySelectorAll(".ways")) e.hidden = true;
});

const manifest = await (await fetch("manifest.json")).json();
for (const e of document.querySelectorAll(".version")) e.textContent = manifest.version;
