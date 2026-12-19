# New tab photos

These photos are bundled with Khoj and shown behind the new tab page, one
each day. They load from the browser itself; nothing is downloaded. Only
photos that are CC0 or in the public domain are accepted here
(`scripts/gen_webui.py` refuses any other licence).

They are placeholders. None is confirmed to be a photo of India, and the
original photo pages on Wikimedia Commons and Unsplash have not been checked
yet. Replace them with verified photos of India before a stable release.

## Adding or replacing a photo

1. Resize the photo to 1920 pixels wide, save it as WebP (quality about 75,
   metadata stripped) and keep it under 250 KB. Put it in this folder.
2. Add an entry to `photos.json`: the file name, a short title and the place
   (English and Hindi; leave the place empty if it is not known), the
   photographer (`author`, empty if not recorded), the collection it came
   from, the licence (`cc0` or `public-domain`) and the page it came from.
3. Add a row to the table below.
4. Check that the clock and greeting stay readable: run the accessibility
   audit (`docs/accessibility.md`), which measures the text contrast over
   every photo.

The page shows the photos in the order of `photos.json`, one per day.

## Where these came from

Every photo comes from an open-source desktop project that redistributes it
in its own Git repository under a written licence statement:

- Budgie Backgrounds,
  https://github.com/BuddiesOfBudgie/budgie-backgrounds (commit
  1bae134be0740d15296ab53c49427bfefa856d46). Its `LICENSE` is CC0 1.0 and
  its README says every image was reviewed as compliant with that licence.
- elementary OS wallpapers, https://github.com/elementary/wallpapers
  (commit e5d614c1ad9190c2b2568f88ee9614a787c686ed). Its `debian/copyright`
  (branch `deb-packaging`) says Unsplash photos published before 8 June 2017
  are CC0.

| File | Title | Author | Licence | Source |
|---|---|---|---|---|
| `tea-gardens.webp` | Amidst the tea gardens | Not recorded (added to Budgie from Wikimedia Commons; camera data uses the India time zone, place not recorded) | CC0 1.0 | https://github.com/BuddiesOfBudgie/budgie-backgrounds/blob/1bae134be0740d15296ab53c49427bfefa856d46/backgrounds/tea-gardens.jpg |
| `granite-ridges.webp` | Granite ridges, Canazei, Italy | Benjamin Voros | CC0 1.0 (Unsplash, before 8 June 2017) | https://unsplash.com/photos/yrwpJwDNSHE |
| `lake-sherburne.webp` | Lake Sherburne, Glacier National Park, USA | US National Park Service | Public domain (US federal work) | https://github.com/BuddiesOfBudgie/budgie-backgrounds/blob/1bae134be0740d15296ab53c49427bfefa856d46/backgrounds/lake-sherburne.jpg |
| `pier-sunset.webp` | Sunset by the pier | Not recorded | CC0 1.0 (Unsplash, before 8 June 2017) | https://unsplash.com/photos/ces8_Bo7bhQ |
| `desert-ridge.webp` | Walking the dunes | Not recorded (added to Budgie from Wikimedia Commons as "Extreme Desert Hike") | CC0 1.0 | https://github.com/BuddiesOfBudgie/budgie-backgrounds/blob/1bae134be0740d15296ab53c49427bfefa856d46/backgrounds/extreme-desert-hike.jpg |
