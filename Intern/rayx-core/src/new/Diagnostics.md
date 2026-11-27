# TODO: rework this doc. refer to Error and Logging docs

# Errors, logging and asserts

For anyone writing code in rayx. Pick by **who can act on the message**.

| Who acts on it | Use | Lives in |
| --- | --- | --- |
| whoever wrote the input | `throw api::InvalidInputError() << ...` | `Error.h` |
| nobody — we have not written it yet | `throw api::UnimplementedError() << ...` | `Error.h` |
| us, from a bug report | `throw api::InternalError() << ...` | `Error.h` |
| the user, but the call still works | `warn() << ...` | `Logging.h` |
| us, while diagnosing | `verbose() << ...` | `Logging.h` |
| nobody — it cannot happen | `assert` / `static_assert` | `<cassert>` |
| us, from inside a kernel | `_assert`, `_debug_assert`, `_warn` | `Shader/Throw.h` |

`warn()` and `verbose()` live in `rayx::detail`, the error types in `rayx::api`. So in `detail`
code you write `warn()` and `api::InvalidInputError`, in `api` code `detail::warn()` and
`InvalidInputError`.

## Errors — `Error.h`

Every exception out of rayx derives from `api::Error`. The message is streamed at the throw site;
the thrown type is not sliced, so `catch (const MalformedRmlError&)` keeps working.

```cpp
throw api::InvalidInputError() << "material not found: '" << material << "'";
throw api::UnimplementedError() << "non-sequential tracing, trace sequentially instead";
throw api::InternalError() << "unknown TraceMode variant: index " << traceMode.index();
```

- **`InvalidInputError`** — the beamline, file or parameter we were handed is not usable. Whoever
  wrote that input reads this message, so say what is wrong and name the offending values
  (`"3 weights for 4 values"`, not `"size mismatch"`). No rayx source location: it would not help
  them.
- **`UnimplementedError`** — the path exists in the api but not in the code yet. Nobody is at
  fault, so just name the feature and the way around it; the type prefixes
  `not implemented yet: ` for you. Always better than a stub that returns something plausible.
- **`InternalError`** — an invariant inside rayx broke. `what()` opens with
  `[rayx bug at Material.cpp:88]`, so the whole message is worth pasting into a bug report. Use it
  for the unreachable branch you still have to write, e.g. the `default:` of a switch that should
  be exhaustive.
- Callers that need to react to one specific cause get their **own derived type**, carrying the
  data they would need (see the `MalformedRmlError` sketch in `Error.h`). When deriving from
  `InternalError`, write the constructor out — an inherited one freezes the source location at the
  using-declaration instead of the throw site.
- rayx never catches its own exceptions. An exception reaching the application always means the
  call produced nothing. If rayx can work around the problem, it is a warning instead.
- Do not throw `std::runtime_error`, `std::invalid_argument` and friends, and do not let
  `std::out_of_range` escape from a `.at()` — check the index and throw ours, with a message.

## Logging — `Logging.h`

Two levels. There is no info level and no error level: a failure is an exception, and everything
that is not worth a warning is diagnosis.

```cpp
warn() << "no gpu device was found on this machine";                  // always written
verbose() << "tracing " << numRays << " ray(s) in " << n << " batch(es)";  // only with api::setVerbose(true)
```

- **`warn()`** — only if the reader would change their input or their expectations because of it. A
  warning means we still produced a usable result; if we cannot, throw.
- **`verbose()`** — for us: which device we opened, what got uploaded, how the batches came out.
  Chatty is fine and the wording is not stable. This is where you add prints while debugging.
- One message is one line, written whole even when several threads trace. No trailing `\n`,
  lowercase, no final period.
- Arguments are evaluated even while verbose is off, so guard an expensive one at the call site:
  `if (api::verboseEnabled()) verbose() << serialize(beamline);`
- **Speak api, not internals.** Whoever reads a message knows the api and nothing else: objects
  and their object ids, sources, surface elements, materials, rays, events, batches. Our own
  bookkeeping — source indices, ir or core structs, buffer slots, platform indices — has no meaning
  to them, so name the api thing instead (`"of source object 3"`, not `"of source 0"`).
- **Nothing per ray.** Count the outcomes and warn once with the total; a problem that belongs to
  one ray belongs in that ray's attributes.
- Never `std::cout` or `printf` in host code. The application picked a destination with
  `api::setLogStream()` (a gui routes it into a panel, a test silences it), and the log mutex is
  what keeps lines from interleaving.
- The `RAYX_LOG` / `RAYX_WARN` / `RAYX_VERB` / `RAYX_EXIT` macros from `Debug/Debug.h` are the old
  way and are not used in here: there is no info level any more, and nothing in rayx terminates the
  process.

## Printing your own types

A type that shows up in messages gets an `operator<<(std::ostream&, const T&)` **next to its own
definition** — never a `toString` helper at the log site. `warn()`, `verbose()` and the error types
each stream through a single template, so one overload serves every message in the codebase, and
every other file can print the type too.

```cpp
// model_common.h, right below RayAttrMask
inline std::ostream& operator<<(std::ostream& os, const RayAttrMask mask) { ... }

verbose() << "recording ray attributes: " << core.attrRecordMask;  // POSITION_X | ENERGY
throw api::InvalidInputError() << "found no device of type: " << mask;
```

- Put the overload in the type's own namespace so ADL finds it: `inline` in the header, or declared
  in the header and defined in the .cpp when it needs internals (see `api::DeviceType`).
- Print the value and nothing else — no label, no newline. The call site writes the sentence.
- A bit mask lists its set bits joined by `" | "` and names the empty case after the enumerator
  (`None`, `Empty`). A small struct prints `field: value, field: value` (see `detail::Device`).

## Asserts

- **`static_assert` first.** Layout and trait requirements cost nothing at runtime — see the
  trivially-copyable checks at the bottom of `model_core.h`.
- **`assert`** for an invariant that holds by construction and that no caller can provoke: an index
  into a buffer we just sized, a count we just computed. It is gone in release builds.
- Which one, when it is close: can a user's input trigger it? → `InvalidInputError`. Is it our bug
  but you want it checked in release too? → `InternalError`. Otherwise → `assert`.
- Do not assert *and* handle the same condition; pick one.

## Device code

Kernels (`ALPAKA_FN_ACC`) cannot throw and have no log stream. `Shader/Throw.h` has printf-style
`_assert` / `_throw` (always on) and `_debug_assert` / `_debug_warn` (only with
`RAYX_DEBUG_MODE`). Prefer recording the failure in the ray — its event type — over printing: a
message in a kernel fires once per ray and buries everything else.

## Quick check before you commit

- bad input → `InvalidInputError`, offending value in the message
- we have not written it yet → `UnimplementedError`
- our bug, detectable at runtime → `InternalError`
- our bug, impossible by construction → `assert`
- user should know, we carry on → `warn()`
- you want to see it while debugging → `verbose()`
- inside a kernel → `_assert`, or the ray's event type
