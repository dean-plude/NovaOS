## Windows Calculator's launch, thirty-third slice: the brush transition

The thirty-third part of item 3 of 0.2.2 "Pulsar" ([plan](releases/0.2.2.md)),
step 32.6 of `Windows.UI.Xaml` on NovaOS
([design](design/windows-ui-xaml.md)).  Calculator's first layout pass
stopped at a brush transition: a border whose background changes reads
how long its colour change should take, and NovaOS's XAML core did not
build that part.  The composition tree's property transitions (brush,
scalar and vector) are now built from Microsoft's sources
(microsoft-ui-xaml, MIT).

- **Tests:** `wuxamltest` changes the background of a `Border` that has a
  `BrushTransition` and reads the transition's `Duration` back.
- **Found:** Calculator does not run in CI, so where its first layout
  pass stops next is not known yet.  The page does not draw yet.
