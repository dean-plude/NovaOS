## A new App Store window

The App Store was one long list of rows.  It is now a shop front
(`kernel/apps/store.c`), after the redesign proposal of Dec 6:

- **Home** leads with a game that ran on NovaOS in last night's tests,
  then shelves: "Games that play well" (ordered by rating), "Everyday
  apps" and "Developer tools", each with "See all".  A shelf holds
  programs that are not runtimes, are not rated Bronze or Borked and did
  not fail the last nightly run.
- **Search**: anything typed goes to the search box in the sidebar and the
  page lists what matches a program's name, publisher, summary or
  category.  Esc clears it.
- **Categories**: Games (split out of Media), Photo and design, Music and
  video, Office, Internet, Developer tools, Utilities.  The catalog gains
  an optional `store_category` (`"games"`), which older NovaOS releases
  skip, so the one `catalog.json` still serves them.
- **Experimental** holds the programs rated Bronze or Borked, which no
  longer sit beside the Platinum ones; Home says how many there are.
- **An app page**: a click on a row or a card opens the program's page
  with its rating and what the rating means, the last nightly result and
  its date, size, version, summary, NovaOS's compatibility note and the
  `winget install` line.  Back, Esc or Backspace returns to where the
  list was scrolled.
- **A download bar** at the foot of the window shows what is being
  fetched or unpacked, a progress bar and Cancel, on every page.
- **My apps** lists what is installed; **Updates** is still NovaOS's own
  update and **Runtimes** is still a page, until Get installs what a
  program needs by itself.
- The rating badge is the rating's name in its colour ("Platinum",
  "Gold", "Silver"; "Verified" without a rating) instead of "Verified:
  Silver".

One pass lays the window out: it paints, or with a point it finds what
is there, so what is drawn and what a click hits cannot drift apart.
The scroll-bar self-test (`290-store-scroll.py`) now drives Home, and
the catalog tests cover `store_category`.

Not in this step, from the proposal: screenshots and real icons from the
nightly tests, `requires` (Get installing runtimes first, a download
queue), app updates and Remove, moving NovaOS's update to Settings, and
building the catalog from the tests.
