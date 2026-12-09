# rayx-lib tests

One binary, `rayx-lib-tests`, built from rayx-lib's own sources plus the tests, with the library's flags. It reaches
the internals the shared library hides. Build it with `-DRAYX_BUILD_RAYX_TESTS=ON`; it lands in `bin/release/` (or
`bin/debug/`) of the build directory, with the material data (`Data/`) beside it.

    ./rayx-lib-tests                          # everything
    ./rayx-lib-tests --gtest_filter=Pipeline_*  # one layer
    ./rayx-lib-tests --rayx-verbose           # with rayx's verbose log
    ctest -L Invariant                         # one layer through ctest

## Principles

- **Tests state what must be true, not what the code does.** Expectations come from physics, from closed forms, and
  from the documented api -- never from reading the implementation and writing down its output. A test written against
  the code agrees with the code's bugs.
- **A failing test is a finding.** It stays failing until the code or the test is shown wrong. Tolerances are never
  loosened to make a test pass; every tolerance says where it comes from.
- **Statistical tests are reproducible and not flaky:** fixed seeds, and tolerances of `K_SIGMA` standard errors
  (`support/Statistics.h`), derived from the sample size.
- **Kernel code is tested on every backend.** `support/Backends.h` lists the compiled backends that have a device;
  `support/DeviceRun.h` runs a device function inside a real kernel, because host and device passes can differ.

## Layers

Each test suite's name starts with its layer, e.g. `Invariant_Mirror`, which is what the filters and ctest labels use.

| layer | checks against | examples |
|---|---|---|
| `Component` | an independent truth for one building block | Rng statistics, complex math against `std::complex`, material tables against closed forms, ray i/o round trips |
| `Invariant` | laws that hold for any input | unit directions, field perpendicular to the ray, energy conserved by passive elements, law of reflection, hits on the surface |
| `Pipeline` | the logic of tracing, not physics | results independent of the batch size, backends agree, same seed same rays, record masks, events in order, errors |
| `Analytic` | closed form results of small beamlines | an ellipsoid images one focus onto the other, the grating equation, Fresnel reflectivity, source distributions |
| `Validation` | invalid input is rejected with `InvalidInputError` | empty distributions, negative counts, record masks of the wrong size. The specification for the validation layer, which does not exist yet: until it does, the rules are documented in `model_api.h` and `Tracer.h`, and the tests are not compiled and their ctest entry is disabled |
| `Reference` | RAY-UI: its beamline files and its own ray exports | imported RMLs traced and compared ray by ray with Ray-UI's csv exports (deterministic sources), the importer's model against beamlines built by hand from the RML, import errors. Where rayx deviates from Ray-UI on purpose, or Ray-UI contradicts itself, the case documents it: `reference/RAYUI_DEVIATIONS.md` |

Later: `Snapshot` (change detection by summary statistics per seed, updated deliberately, never mistaken for
correctness).

## Conventions (what the api means)

- Units: lengths in mm, angles in rad, photon energies in eV. Exception: the thicknesses of coating layers and
  foils are in nm.
- Coordinates are right-handed: the beam travels along +z, y is up, so x points to the left looking downstream.
- A source emits along its local +z. A ray's direction is built from a horizontal angle phi and a vertical angle psi:
  `(cos psi sin phi, -sin psi, cos psi cos phi)`. A source's local electric field is given in the ray's own frame:
  first component horizontal (the direction phi grows in), second vertical.
- An element's surface lies in its local xz plane, its normal along local +y. A ray arriving at grazing angle theta
  travels along local `(0, -sin theta, cos theta)`; a mirror reflects it to `(0, sin theta, cos theta)`.
- `globalTransform` maps an object's local frame to the global one.
- Events at a source are recorded in the source's frame, events at an element in that element's frame.
- Sequential tracing: one source, at index 0 of the beamline's objects; the elements are visited in the order they
  are listed, each at most once. Event 0 of a ray is its emission at the source (`EventType::Emitted`), then one event
  per element hit, `path_event_id` counting up from 0. A ray that misses the next element ends there, and nothing is
  recorded for the miss: its last event is simply its last.
- `support/Beamline.h` builds beamlines along these conventions: `mirrorAt`, `screenAt`, `pointSource`, `detector`,
  `trace`.

## Writing a test

Put it in the directory of its layer; the build picks up every `.cpp` below `tests/`. Use the helpers in `support/`
rather than repeating geometry. Name suites `<Layer>_<Subject>` and tests after the property they check.
