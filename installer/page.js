// Language and version of the install page. The installation itself is done by esp-web-tools/.
const titles = { en: "Install Spulwart", de: "Spulwart installieren" };

function setLanguage(lang) {
  document.documentElement.lang = lang;
  document.title = titles[lang];
  for (const b of document.querySelectorAll("nav button")) b.setAttribute("aria-pressed", String(b.dataset.lang === lang));
}

for (const b of document.querySelectorAll("nav button")) b.addEventListener("click", () => setLanguage(b.dataset.lang));
setLanguage(navigator.language.toLowerCase().startsWith("de") ? "de" : "en");

const manifest = await (await fetch("manifest.json")).json();
for (const e of document.querySelectorAll(".version")) e.textContent = manifest.version;
