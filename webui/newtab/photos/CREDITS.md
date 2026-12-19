# New tab photos

These photos are bundled with Khoj and shown behind the new tab page, one
each day. They load from the browser itself; nothing is downloaded. Only
photos that are CC0, in the public domain, or CC BY (2.0, 3.0 or 4.0) are
accepted here; `scripts/gen_webui.py` refuses any other licence. ShareAlike
and NonCommercial licences are not accepted.

All of them are photos of India from Wikimedia Commons, chosen from its
Featured, Quality and Valued image categories for India. The list was made
by `scripts/commons_photos.py` and the files were prepared by
`scripts/commons_photo_prep.py` (the `commons-photos` workflow).

## Adding or replacing a photo

1. Resize the photo to 1920 pixels wide, save it as WebP (quality about 75,
   metadata stripped) and keep it under 300 KB. Put it in this folder.
2. Add an entry to `photos.json`: the file name, a short title and the place
   (English and Hindi; leave the place empty if it is not known), the
   photographer (`author`, empty if not recorded), the collection it came
   from, the licence (`cc0`, `public-domain`, `cc-by-2.0`, `cc-by-3.0` or
   `cc-by-4.0`) and the page it came from. CC BY photos need the
   photographer's name in `author`.
3. Add a row to the table below.
4. Check that the clock and greeting stay readable: run the accessibility
   audit (`docs/accessibility.md`), which measures the text contrast over
   every photo.

The page shows the photos in the order of `photos.json`, one per day.

## Credits

Each photo was cropped to 3:2 and resized to 1920 by 1280 pixels for Khoj,
and saved as WebP. The new tab shows each photo's title, place,
photographer, licence and a link to its Commons page, which together meet
the CC BY attribution terms.

| File | Title | Photographer | Licence | Source |
|---|---|---|---|---|
| `himalaya-alpenglow.webp` | Evening light on the Himalaya, Nata Dol, Uttarakhand | Shivam Maini | CC BY 4.0 (https://creativecommons.org/licenses/by/4.0) | https://commons.wikimedia.org/wiki/File:Panorama_showing_Alpenglow_on_Himalayan_Peaks.jpg |
| `darjeeling-tea.webp` | Tea gardens on the hills, Darjeeling, West Bengal | Vyacheslav Argenberg | CC BY 4.0 (https://creativecommons.org/licenses/by/4.0) | https://commons.wikimedia.org/wiki/File:Darjeeling,_India,_Tea_plantations_on_hills.jpg |
| `andaman-sea.webp` | Andaman Sea, Havelock Island, Andamans | Vyacheslav Argenberg | CC BY 4.0 (https://creativecommons.org/licenses/by/4.0) | https://commons.wikimedia.org/wiki/File:Andaman_Sea,_Andaman_Islands.jpg |
| `kerala-houseboats.webp` | Houseboats on the backwaters, Kerala | Vyacheslav Argenberg | CC BY 4.0 (https://creativecommons.org/licenses/by/4.0) | https://commons.wikimedia.org/wiki/File:Kerala_backwaters,_Houseboats,_India.jpg |
| `havelock-mangrove.webp` | A mangrove tree on the beach, Havelock Island, Andamans | Vyacheslav Argenberg | CC BY 4.0 (https://creativecommons.org/licenses/by/4.0) | https://commons.wikimedia.org/wiki/File:Havelock_Island,_Mangrove_tree_on_the_beach,_Andaman_Islands.jpg |
| `nako-lake.webp` | Nako Lake, Kinnaur, Himachal Pradesh | Snotch | CC BY 2.0 (https://creativecommons.org/licenses/by/2.0) | https://commons.wikimedia.org/wiki/File:Nako_Lake_and_Nako_Village,_Himachal_Pradesh.jpg |
