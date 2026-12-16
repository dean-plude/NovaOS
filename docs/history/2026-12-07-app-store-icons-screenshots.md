## App Store: real icons and screenshots from the nightly tests

The second step of the App Store redesign: the Store's pictures now come
from the nightly app tests instead of coloured letter tiles.

- Each app corpus job takes the program's icon from the `.exe` in the
  download its test used (`tools/ci/store_icon.py`: the catalog's `exe`
  or the `.exe` the test starts, from a zip directly or unpacked with
  7-Zip; the largest image of its first icon group, 128x128).
- The nightly **Corpus result** job publishes those icons and each
  test's own screenshot (640x400) beside `store-badges.json` on the
  `store-badges` branch, under names that carry their content's hash, and
  each badge names its `icon` and `screenshot`.
- The Store fetches the pictures it lacks one at a time after a refresh
  and when it opens (an open app page's screenshot first), keeps them in
  `C:\Windows\AppStore\Media`, deletes the ones no badge names, and
  draws them: the icon wherever the letter tile was, the screenshot on
  game cards, on Home's lead and on the app page ("Running on NovaOS").
  Programs without pictures keep their tiles; older releases skip the
  new fields.

See [app-store-catalog.md](../app-store-catalog.md#icons-and-screenshots).
Still to come from the proposal: `requires` and a download queue, app
updates and Remove in My apps, NovaOS's update in Settings, and building
the catalog from the tests.
