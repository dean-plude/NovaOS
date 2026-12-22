## ArtCraft windows checked against screenshots

Nine ArtCraft apps (CADCraft, DeckCraft, DesignCraft, FilmCraft,
GridCraft, LightCraft, PdfCraft, SoundCraft and WordCraft) had their
reference screenshots turned off on 2026-12-03, while their windows
were still wider than the screen. Their tests now maximize each window
(it opens beside the Terminal) and compare it with a screenshot again,
so a change that breaks how one of them draws fails the test.

WordCraft's test also types a line into a new document and closes it
without saving. Closing asks whether to save the changes, so a test's
closing steps can now be clicks as well as keys. LightCraft waits until
its film strip has drawn its thumbnails before the shot is taken.
