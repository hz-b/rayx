# Where rayx deviates from Ray-UI

rayx is allowed to differ from Ray-UI, but every difference should be known and understood. The Reference tests
compare imported RAY-UI beamlines ray by ray with Ray-UI's own exports (`RayUiComparison.cpp`). A case that differs
for an understood reason carries a `KnownDeviation`: its bounds are the measured deviation with a small margin, so the
test still fails on any further drift. This file explains each of them.

Deviations by design are where rayx chose to do something else than Ray-UI. Quirks are where Ray-UI's data contradicts
itself, and rayx cannot match it.

## By design

### Toroid intersection

Cases: `toroid`, `toroid_swapped`, `ToroidGrating`, `ReflectionZonePlateDefault200Toroid`.

rayx finds a ray's hit on a toroid by Newton's method along the ray, stopping at steps below 1e-9 mm and taking the
last step too. Ray-UI stops at steps below 1e-4 mm and keeps the point from before the last step, so its hits lie up to
several micrometres off the surface. rayx requires its hits to lie on the surface
(`Invariant_Mirror.ToroidHitsLieOnSurfaceAndReflect`).

Evidence: with Ray-UI's stopping rule built in, all four cases match Ray-UI within the normal tolerances (1e-8 mm,
1e-10), so the stopping rule is the whole difference.

Size: 1e-6 to 1e-5 mm in position at the toroid's image plane, 1e-9 to 2e-8 in direction. On the toroidal reflection
zone plate the slightly different hit tilts the normal by 3e-6 rad, which a metre further on is 4e-3 mm.

## Ray-UI quirks

### Crystal frame export

Case: `Crystal_AtCrystal`.

Ray-UI's export of the rays at the crystal (`crystalRayUI.csv`) has an x coordinate 7.1e-5 mm off the straight line
from the source, for a ray that travels in the plane y = 0 and so must hit at x = -0.0325 - 10000 tan(0.5 mrad) =
-5.03250041667 mm. rayx has exactly that; its directions equal Ray-UI's to the last digit. Ray-UI's own export of the
same rays at the image plane (`crystal.csv`) is consistent with the straight line, and the case `Crystal`, which
compares there, matches within the normal tolerances. Why Ray-UI writes another x in the crystal's frame is unknown.

## Open questions

### Handedness of circular polarization

The importer reads RAY-UI's `circularPol` as S3 = 2 Im(Ex conj(Ey)), the opposite sign of the textbook
V = 2 Im(conj(Ex) Ey) that rayx's Stokes parameters follow. Which convention RAY-UI uses is unknown, and no test can
tell: every RML here has `circularPol` 0. If RAY-UI follows the textbook, an imported `circularPol` of +1 has the wrong
handedness, and the fix is the sign of the phase in `readPolarization` (`src/rayx/detail/Io/Rml/RmlSources.cpp`). A Ray-UI
beamline with circular polarization, a reflection with a phase shift and an export of the Stokes parameters would
settle it.
