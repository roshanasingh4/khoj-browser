# khojbrowser.tech

The landing page for Khoj. Plain HTML, CSS and JavaScript. There is no build
step, and the page makes no requests to any other server: fonts, images and
scripts are all served from this folder.

## Files

| File | What it is |
| --- | --- |
| `index.html` | The landing page, with English text in the markup |
| `install.html` | How to install on Windows, Mac and Linux, why the warnings appear, and how to check the file |
| `guide.html` | How to use Khoj, for guardians, students and teachers |
| `hi.js` | Hindi text for `index.html` and the shared header and footer, keyed by the `data-i18n` attributes |
| `hi-install.js`, `hi-guide.js` | Hindi text for the other two pages, loaded after `hi.js` |
| `main.js` | Language switch, date-dependent text, the "looks like your device" badge and scroll reveals |
| `styles.css` | All styles, light and dark |
| `fonts/` | Self-hosted fonts and their licences |
| `img/guide/` | Pictures of Khoj's pages for the guide, in English and Hindi |
| `img/` | Logo, favicons, the social preview image (`og.png`) and the photo in the new tab drawing (`newtab-himalaya.webp`) |
| `CNAME` | The custom domain for GitHub Pages |

## The idea

Calm and plain, in the same style as Khoj's new tab. Everything sits in one
centred container, so every section shares the same left and right edges.
White cards on a warm off-white page, one blue for actions and links, and
tinted bands to separate sections. The page opens with the promise and a
drawing of the new tab, then explains the name (with the dictionary entry
for खोज), walks through an ordinary school night, speaks to guardians, lists
exactly what leaves the computer, and ends with downloads and short answers.
No hand-drawn marks or toys.

## Preview

```sh
python3 -m http.server --directory site 8420
```

Then open `http://localhost:8420/`. Add `?lang=hi` for Hindi. The page
follows the system's light or dark setting.

## After changing a stylesheet or script

Run `python3 scripts/stamp_site.py`. It puts a fingerprint of each `.css` and
`.js` file in the pages' links (`styles.css?v=...`), so no browser or hosting
cache shows a new page with an old stylesheet. `lint.yml` checks it.

## For each release

The download links, file names and commands name the version, and the guide
describes that version. After a release is **published** (not before, or the
links do not work):

1. Replace the old version number in `index.html`, `install.html`,
   `guide.html`, `hi.js`, `hi-install.js` and `hi-guide.js`
   (`grep -rn '0\.2\.0' site`). Read each match: some lines are about one
   version on purpose, such as the note on the Google account request.
2. Describe what changed in `guide.html`, and only what is in the release.
3. Take new pictures for `img/guide/` if those pages changed. They come from
   the preview server (`webui/dev/server.mjs`), 900 pixels wide at 2x, saved
   as WebP 1200 pixels wide.
4. Once, when 0.3.0 is published: point the download links at
   `https://github.com/roshanasingh4/khoj-browser/releases/latest/download/khoj-windows-x64-setup.exe`
   (and `khoj-macos-arm64.dmg`, `khoj-linux-x64.deb`), use the same names in
   the commands, and take the version number out of the download text. 0.3.0
   is the first release with these names, and they always give the newest
   version, so the links never need changing again.
5. When 0.3.0 is out, remove `pvFix` and the "Google account check" row
   (`lg9a` to `lg9c`), because patch 0029 removed that request.
6. Android is a try-out (ADR 0032): its links name
   0.2.0. Drop the "still to come" line once Android has phishing warnings, and
   keep it until then.

The header and footer are the same in all three pages. Change them together.

## Text and translations

Every string has a `data-i18n` key. The English is in the page; the
Hindi is in `hi.js`, `hi-install.js` or `hi-guide.js` under the same key.
Run `node --check site/hi.js` after a change: one unescaped quote turns off
all the Hindi. Attribute text uses
`data-i18n-attr="attribute:key"`. When you add or change a string, add the
Hindi too. Follow the project's writing rules: plain words, no em dashes,
अभिभावक for parent or guardian, and खोज for Khoj in Hindi text.

## Fonts and licences

All fonts are under the SIL Open Font License 1.1. The licence for each is
in `fonts/`. None of them declares a Reserved Font Name, so the subsetted
files can keep their names.

| Font | Used for | Files |
| --- | --- | --- |
| Fraunces | Headings and italic notes | `fraunces-latin.woff2`, `fraunces-italic-latin.woff2` |
| Manrope | Body text | `manrope-latin.woff2` |
| Tiro Devanagari Hindi | The big खोज and Hindi headings | `tiro-deva.woff2` |
| Mukta | Hindi body text | `mukta-400-deva.woff2`, `mukta-600-deva.woff2` |

The files were made smaller with fontTools:

- Fraunces is pinned to SOFT 100 and WONK 1, with weight kept between 300
  and 700, then cut to Latin.
- Manrope is cut to Latin.
- The Devanagari fonts keep the whole Devanagari block and all layout
  features, so new Hindi text still shapes correctly.

`unicode-range` in `styles.css` means the Devanagari fonts only download
when Devanagari text is on screen. The English page loads Tiro only, for the
big खोज.

## Photo

The hero draws Khoj's new tab in HTML and CSS, over the same photo the
browser bundles in `webui/newtab/photos/`. `img/newtab-himalaya.webp` is
`himalaya-alpenglow.webp` resized to 1440 by 960 pixels (WebP, quality 72).

| File | Title | Author | Licence | Source |
| --- | --- | --- | --- | --- |
| `newtab-himalaya.webp` | Evening light on the Himalaya | Shivam Maini | CC BY 4.0, cropped and resized | https://commons.wikimedia.org/wiki/File:Panorama_showing_Alpenglow_on_Himalayan_Peaks.jpg |

The footer credits it too. If the browser's photo changes, change this one,
its row here, and the `mPhotoTitle`, `mPhotoFrom` and `fFonts` text in
`index.html` and `hi.js`.

## Deploying later with GitHub Pages

Nothing deploys this folder yet. When the owner is ready:

1. Add a workflow that uploads `site/` with `actions/upload-pages-artifact`
   and publishes it with `actions/deploy-pages`, or set Pages to deploy from
   a branch that contains this folder at its root.
2. In the repository settings, under Pages, set the custom domain to
   `khojbrowser.tech` (the `CNAME` file already says this) and turn on
   "Enforce HTTPS".
3. At the domain's DNS provider, point the apex domain at GitHub Pages with
   the A and AAAA records listed in GitHub's Pages documentation, and add a
   `www` CNAME record to `roshanasingh4.github.io`.

Before publishing, check that the page still makes no requests to other
servers. This site has no trackers, and the footer says so.
