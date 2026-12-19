# khojbrowser.tech

The landing page for Khoj. Plain HTML, CSS and JavaScript. There is no build
step, and the page makes no requests to any other server: fonts, images and
scripts are all served from this folder.

## Files

| File | What it is |
| --- | --- |
| `index.html` | The page, with English text in the markup |
| `hi.js` | Hindi text, keyed by the `data-i18n` attributes in `index.html` |
| `main.js` | Language switch, date-dependent text, the "looks like your device" badge and scroll reveals |
| `styles.css` | All styles, light and dark |
| `fonts/` | Self-hosted fonts and their licences |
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

## Changing the download links

The builds are not out yet, so every download button points to
`https://github.com/roshanasingh4/khoj-browser/releases/latest` and has a
`<!-- TODO: real download URL -->` comment next to it. Each button carries a
`data-platform` attribute:

| `data-platform` | File |
| --- | --- |
| `windows` | `khoj-X.Y.Z-windows-x64-setup.exe` |
| `macos` | `khoj-X.Y.Z-macos-arm64.dmg` |
| `linux` | `khoj-X.Y.Z-linux-x64.deb` |
| `android-arm64` | Android 64-bit `.apk` |
| `android-arm` | `khoj-X.Y.Z-android-arm.apk` (32-bit, for budget phones) |

When a release exists, replace each `href` with the release asset URL, for
example `https://github.com/roshanasingh4/khoj-browser/releases/latest/download/<file>`
if the file names stop carrying the version, or the versioned URL otherwise.
Then remove the TODO comments and update the "Nearly ready." text in both
`index.html` and `hi.js`.

## Text and translations

Every string has a `data-i18n` key. The English is in `index.html`; the Hindi
is in `hi.js` under the same key. Attribute text uses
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
