# XTEngine Unit Tests

Standalone Qt Test suite for the C++ library. Test sources are compiled
directly into the test app (no full library build needed), so the suite only
requires Qt (core, gui, testlib, multimedia) — no ffmpeg usage, no other
system dependencies.

## Run

Linux/macOS:

    src/tests/run_tests.sh

or manually:

    cd src/tests/build
    qmake ../XTEngineTests.pro
    make
    ./XTEngineTests

Windows / Qt Creator: open `src/tests/XTEngineTests.pro` as a project and run.

Note: on minimal systems the test binary may fail to start with
`libgssapi_krb5.so.2: cannot open shared object file` (a runtime dependency
of Qt6Network). Point `LD_LIBRARY_PATH` at a directory containing the
Kerberos libs (libgssapi_krb5, libkrb5, libk5crypto, libkrb5support,
libkeyutils) to run the suite.

GitHub Actions: install Qt (e.g. `qt6` via the `qt/qtdownload` setup or a
prebuilt kit), then run the same qmake/make/execute steps.

## Adding tests

- New test class: add `t_<name>.h/.cpp` and register the source in
  `XTEngineTests.pro` (SOURCES/HEADERS).
- New class under test: add its `.cpp` to SOURCES in `XTEngineTests.pro`.
- Test fixtures: commit binary files under `data/` (tests must not generate
  them at runtime).

## Current coverage

`t_imagefactory.cpp` — `ImageFactory::isAnimatedImageFile()` (animated/static
GIF, WebP, APNG/PNG, AVIF + missing/resource/empty path edge cases) and
`ImageFactory::staticFirstFrameJpeg()` (valid JPEG output, graceful empty
fallbacks, cache hit, cache invalidation on file change).

`t_funscripthandler.cpp` — the amplitude modifier (local-center scaling,
clamping, roaming bands, flat runs, single action, final point) and the
`getPosition()` action stream, plus the script metadata parsing:
`parseScriptInfo()` (full metadata, absent properties keep defaults,
explicit `inverted`/`paid` false vs absent, wrong JSON types ignored,
duration from number/string, regular files, SFMA `channels[track]`
targeting, missing-track fallback, missing/invalid files) and
`readScriptJson()` (valid/missing/invalid file).

`t_scriptinfo.cpp` — `ScriptInfo` `==`/`!=` (identical, and a data-driven
test flipping each metadata field one at a time) and serialization
(`toJson`/`fromJson` round-trip, old saved metadata without the new keys
loads with defaults, QDataStream round-trip, `FunscriptMetadata`
`toJson`/`fromJson` round-trip).

`t_xmath.cpp` — `XMath` range mapping (int/qint64/double overloads,
endpoints, reversed input), `constrain`, `middle`, `min`, `reverseNumber`,
`lerp`, `calculateSpeed`, `roundTwoDecimal`/`roundThreeDecimal`, `random`
(bounds), `randSine` (known angles + random-amplitude bounds) and
`calculateMD5` (matches `QCryptographicHash`, empty for a missing file).

`t_simplecrypt.cpp` — `SimpleCrypt` string/byte-array round-trips (incl.
empty + unicode), no-key error, `hasKey`, wrong-key integrity failure,
checksum/hash integrity modes, compression modes, non-determinism and
`lastError` clearing.

`t_crypthandler.cpp` — `CryptHandler::encryptPass` (deterministic, matches
Keccak-512, 128 hex chars) and `checkPass` (correct/incorrect).

`t_medialibrarycache.cpp` — `MediaLibraryCache` list behaviour
(append/prepend/at/value/indexOf/remove/update/clear) and every `findItemBy*`
lookup (ID, index, name, name-no-extension, media path, partial media path,
thumb path, partial thumb, subtitle, partial subtitle, alt script
(ignoring MAIN scripts), partial alt script, metadata key (case-sensitive),
reference) plus `getProgress`.

`t_jsontools.cpp` — `JsonTools::toStringList` (empty, strings, non-string
values become empty strings).

`t_stringutil.cpp` — `StringUtil::similarity` (identical, both empty, known
edit distances, empty vs non-empty).

`t_fileutil.cpp` — `XFileUtil` name/path helpers (`getNameNoExtension`,
`getPathNoExtension`, `getSeperator`), `getFunscriptPaths` (single/multiple
extensions, trailing slash), the directory relationship checks
(`isDirParentChildOrEqual`, `isDirParentOrEqual`, `isDirChildOrEqual`) and
`searchForFileRecursive` (nested found / not found).

`t_arrayutil.cpp` — `ArrayUtil::FindByValue` (found, not found, first match).

`t_heatmap.cpp` — `HeatMap::drawSvg` (zero duration, empty actions, valid
SVG, slow=green / fast=dark-red velocity bands, actions beyond duration
skipped), `getMaxHeat` (empty, timestamp), the async
`requestSvg`/`durationReported` flow (with-duration emits, pending held,
flush on report, mismatch discards, no-pending no-op, empty actions no-op)
and `drawPixmap` null-paths.

`t_tcodefactory.cpp` — `TCodeFactory::calculate` (None axis no-op, adds
channel, full-range endpoints, negative axis drives the parent channel's
lower half, no duplicate, zero-then-nonzero replace) and `formatTCode`
(single channel, zero padding, clamp to min/max, multiple channels, empty
channel skipped).

`t_funscriptsearch.cpp` — `FunscriptSearch::searchForFunscriptDeep`
(nested found, not found, extension respected) and the async
`searchForFunscript` (`searchFinish` emitted with the co-located funscript,
empty path when not found).

`t_loghandler.cpp` — `LogHandler::getLevel` (all levels), the user-debug
flag round-trip, and that the log functions are side-effect free.

`t_mediaactions.cpp` — `MediaActions` add/has (TCode + channel-profile),
`GetOtherActions` by type and merged (NONE), remove, and edit (rename).

`t_medialibrarysettings.cpp` — `MediaLibrarySettings` set/get per
`LibraryType`, add (new path, duplicate/child/parent rejected), remove by
value/index, clear, `getLast`, exclusion-must-be-child validation, and a
`Load`/`Save` round-trip.

`t_qsettings_json.cpp` — `JSONSettingsFormatter` (format usable, scalar/list/
nested-key round-trips, missing key default).

`t_migration.cpp` — `Migration` pure QSettings migrations: `MigrateTo592`
(version string), `MigrateTo61` (version parse, first-load no-op),
`MigrateTo610` (videoIncrement move, no-op when migrated).

`t_mediaformat.cpp` — `MediaFormat::probeFFmpegCodecs` returns a well-formed
result (FFmpeg may be unavailable).

`t_settingshandler.cpp` — `SettingsHandler` initialized in an isolated
location (`QStandardPaths` test mode, so real user settings are never
touched): the static extension lists, `buildTimeStampFromMacros` (ISO 8601 +
invalid), version constants, initialized settings, and `getTCodePadding`.

`t_settingsbase` is covered indirectly through `t_medialibrarysettings.cpp`
(`MediaLibrarySettings` is a concrete `SettingsBase`).
`t_tcodechannellookup` is exercised throughout `t_tcodehandler`,
`t_funscripthandler`, `t_tcodefactory` and `t_settingshandler`.
