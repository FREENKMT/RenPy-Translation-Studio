# Ren'Py Translation Studio

Native C++23 translation maintenance application for existing Ren'Py games.
The original Ren'Py runtime translation system is **not replaced**. The project
does not contain any files from the inspected game.

## What it does

- Opens normal Ren'Py development projects, game folders, and unpacked macOS
  bundles for inspection.
- Scans dialogue blocks and old/new string translations across languages.
- Provides a native desktop editor with language selection, a searchable virtual
  entry list, original/current/edit fields and validation.
- Stages multiple edits together, previews/imports CSVs, validates edited
  placeholders and backs up each modified file before writing.
- Suggests exact-source translations from the same language's existing valid
  entries. Multiple suggestions can be reviewed. Suggestions are never applied
  automatically.
- Saves revision-aware reviewed marks (useful for identical names, numbers, or
  other intentionally unchanged text); the review is invalidated when either
  the original text or its translation changes.
- Creates local baselines of supported source fields, compares new, changed and
  removed entries, and exports only visible selections.
- Delegates translation generation and missing-count checks to the configured
  Ren'Py SDK, optionally for all languages, and exports per-language CSV deltas
  from that generation run.
- Includes a font manager for language-specific GUI/style bindings, resource validation, glyph coverage, font-file previews, and safe font assignment.
- Audits empty, identical, and potential placeholder/formatting issues. Identical
  texts may be legitimate; token issues are review leads rather than proof of a
  bad translation. Complex or commented-out sections are skipped conservatively.

## Build — macOS

Install Xcode command-line tools (if not already installed), Homebrew, CMake
and wxWidgets 3.2+:

```sh
brew install cmake wxwidgets freetype
```

Open Terminal in the extracted project directory, then run:

```sh
bash build-macos.sh
open build/macos/RenPyTranslationStudio.app
```

Alternatively open the root CMakeLists.txt in Rider/CLion or use the CMake
desktop preset:

```sh
cmake --preset desktop -DwxWidgets_CONFIG_EXECUTABLE="$(command -v wx-config)"
cmake --build --preset desktop
ctest --preset desktop
open build/desktop/RenPyTranslationStudio.app
```

Requires a compiler with C++23 support. wxWidgets must be discoverable through
wx-config. This deliverable contains source, not a prebuilt or signed macOS app.

## Build — Windows

Install Visual Studio 2022 C++ toolchain, CMake, and wxWidgets 3.2+.
For example, build wxWidgets using a compatible compiler/toolchain or use
vcpkg and its CMake toolchain file. Make wxWidgets discoverable to CMake
(through wxWidgets_ROOT_DIR and wxWidgets_LIB_DIR for a standalone build, or
by configuring the appropriate vcpkg toolchain).

```powershell
cmake -S . -B build -DSTUDIO_BUILD_GUI=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

For CMake CLI/core tests without any GUI dependency:

```sh
cmake --preset core-only
cmake --build --preset core-only
ctest --preset core-only
```

The desktop GUI source uses wxWidgets' native controls; it has no Python
runtime, web server, browser, or third-party online API requirement.

## Recommended developer workflow

1. Open a trusted original Ren'Py project. Select a language and click **Audit all**
   or view the entry list. Click **Review notes** for unsupported structures.
2. Select the matching Ren'Py SDK. On a working copy, use **Count missing** to
   count missing native translation IDs. Use **Sync all + delta** after adding
   game dialogue. This backs up existing translation scripts before invoking
   the native SDK and writes separate CSVs of new or source-changed supported
   fields generated in that run to a selected folder.
3. For direct editing, click an entry, edit text, stage it, and save pending
   edits together. Existing identical texts can be marked reviewed.
4. For external translators, select a filter and export the visible entries.
   Translators fill only the translation column. Import and review the preview;
   accept to write approved changes.
5. For tracking changes between separate development sessions, click **Save
   baseline** before editing the original game. Once Ren'Py has generated
   translations, reopen/reload the language and click **Changes**. Export the
   filtered list. Advance the baseline only after reviewing the entire update.
6. Run official Ren'Py lint/compile and in-game language tests before release.

**New language:** creates native translation files using Ren'Py. The developer's
custom language selector, flag asset, fonts, and layout choices are not guessed
or modified by Studio.

## Font Manager (1.1.1)

Open a project, choose a language, and click **Fonts…** in the main window.

- The manager recognizes direct font assignments in localized
  `translate language python:` and `translate language style NAME:` blocks.
  Direct base `gui.rpy` font definitions are displayed as read-only references.
  References such as `font gui.text_font` and `gui.button_text_font = gui.interface_text_font`
  resolve through their actual role and are preserved; dynamic expressions,
  ambiguous repeated assignments, and complex/nested Python are not automatically
  rewritten.
- **Audit all fonts** reports existing explicit definitions that resolve to loose
  font resources. Ren'Py normally prefers the language-specific file in
  `game/tl/<language>/<resource>` over the shared file in `game/<resource>`.
  Case mismatches are reported, even on a case-insensitive filesystem when
  detectable. Custom resource search paths, font groups, archived RPA resources
  and generated/decompiled assets cannot be fully resolved by Studio.
- **Choose project font** lists existing loose TTF/OTF and font collections.
  **Import font** checks the selected local font and copies it into
  `game/studio_fonts/`. Existing files are never overwritten; identical font
  imports are reused. The developer must have a license to distribute the font.
  Importing does not assign the font to any role.
- Select a local literal definition, choose a resource, click **Stage**, then
  **Save staged changes**. The app validates paths and stale source bytes,
  creates a backup, and edits only the existing quoted path. It preserves aliases,
  style properties, BOMs, comments and line endings.
- **Copy language settings** stages matching concrete font roles from another
  language of the same project when their resources exist. It does not replace
  alias/dynamic assignments or invent unmatched roles.
- **Create style.rpy** generates standard font assignments for a new language
  folder which has no existing font definitions or style.rpy. It never
  overwrites an existing configuration; the developer should review
  project-specific roles and customize name/interface fonts as needed.
- **Check glyph coverage** analyzes unique Unicode characters in all supported
  translated fields, just dialogues, just strings, or the sample. It excludes
  typical Ren'Py tags/interpolations/escaped whitespace and lists missing code
  points ordered by occurrence. The result is deliberately broad: a given
  font may only display a subset of those strings in-game. It does not evaluate
  text shaping, font fallback groups, leading/trailing whitespace behavior,
  inline font switches, complex tags, resource-path overrides, or layout.
- **Render preview** rasterizes sample text using the actual selected font file
  if FreeType is linked. It does not simulate Ren'Py's line breaks, shaping,
  right-to-left rendering or fallback. A font collection uses its first face.
  FreeType is optional; without development headers, the fallback OpenType
  Unicode cmap reader still checks glyph coverage for typical TTF/OTF fonts
  (formats 0, 4, 6, 12, 13), but there is no raster preview. Install FreeType
  and reconfigure CMake to enable the preview.

On macOS:

```sh
brew install freetype
bash build-macos.sh
open build/macos/RenPyTranslationStudio.app
```

For Windows, install FreeType via the same toolchain as wxWidgets (for example
vcpkg), then reconfigure. CMake detects FreeType automatically when available.
To explicitly disable it: `-DSTUDIO_ENABLE_FREETYPE=OFF`.

CLI font operations:

```sh
renpy-studio-cli fonts "/path/to/project"
renpy-studio-cli fonts "/path/to/project" japanese
renpy-studio-cli font-coverage "/path/to/project" japanese "Fonts/example.ttf" dialogue
renpy-studio-cli font-import "/path/to/project" "/path/to/local-font.ttf"
```

The audited supplied scripts include 12 localized font definitions per language
(216 total). The supplied archive has no loose font files, so file availability
and the actual fonts' coverage require the complete project. Studio was tested
with a generated minimal font fixture and a locally installed test font; no
game fonts or game content are included in this archive.

### CSV editing (1.2)

**Export CSV** is now the translator-facing format:

| ID | Original | Translation |
| --- | --- | --- |
| T0123456789ab-00001 | Good morning! | Guten Morgen! |
| T0123456789ab-00002 | Settings |  |

The example IDs and text above are illustrative. Existing translations are already
filled into the editable Translation column. Empty cells and untouched prefilled
translations make no changes on import. Translators edit that column only; do not
change IDs or Original. Ren'Py placeholders, tags and escape sequences must be
preserved. The CSV is UTF-8 with a BOM. Import columns as **text**, disable formulas
and automatic date/number conversion in spreadsheet software. Formula-like text
may have a protective leading apostrophe as before. Comma-delimited exports and
semicolon-delimited returns with the same headers are supported.

The developer's project keeps each export's full mapping, source revision,
language, and current translation in a separate private
`.renpy-studio/exports/<package>.rtsmap` file next to game/. **Only send the
three-column CSV to the translator.** Do not delete the mapping file until the
returned work is fully imported or abandoned. Keep it with the original project;
if moving to another computer, securely copy that project's exports metadata
along with it. An edited row whose source or previous translation changed will
be rejected, while an untouched prefilled row is never allowed to overwrite
another developer's change. Row order is irrelevant; partial sets of rows can
be returned. Duplicate IDs, unknown/missing mappings, changed original text,
and cross-language imports are rejected. Re-importing an already-applied
translation makes no change.

**Detailed CSV** remains available for technical review or map-free interchange
using the legacy ten-column format (edit only its blank “translation” column).
Both formats are accepted by Import CSV. Legacy exports remain usable. SDK delta
exports now use the three-column translator format by default.

Text fields contain Ren'Py string content without surrounding quotes. Use
existing escapes such as `\n` and preserve placeholders such as `[player_name]`
and tags such as `{b}`. Escape a literal quote if needed. The validation checks
a conservative multiset of placeholders, tags and escaped whitespace, which
allows reordering but rejects changes automatically. Developers can manually
review legitimate formatting changes outside Studio.

### Metadata and safety

- `.renpy-studio/` is created next to game/ and stores review metadata,
  snapshots and translator export maps (including original text and translation
  values).
  Keep this directory private or share it only with authorized project members.
- `.renpy-studio-backups/` is next to game/. Each write/generation creates
  timestamped snapshots of the affected translation files. Restore by copying
  the corresponding backup tl/ files into game/tl/. Native SDK generation may
  additionally create new scripts or caches; use version control and a full
  project backup to undo it completely.
- SDK operations execute the selected trusted SDK and may load game's Python
  code. Never run SDK commands on unknown or incomplete decompiled games.
- Imports verify the original and current text against the export; preview and
  write verify affected files still match the loaded bytes. Changed byte ranges
  are replaced without reformatting the file. Existing BOM/line endings and
  surrounding game logic are preserved. Avoid simultaneous editing or SDK
  generation in another process. A failure during multiple-file writes can
  require restoration from backup.
- Supported syntax: conventional UTF-8 Ren'Py translation blocks with matching
  source comment and simple say statements containing one or two quoted fields,
  and standard old/new string pairs. Source and target structure must match;
  duplicate keys, #ignore directives, custom statements, multiline/complex
  literals, code/style blocks, and differing speaker statements are not edited.
  Review skipped entries manually. Translation memory uses exact source matches
  only; it is not machine translation. No game data is sent anywhere.
- Source ID changes: explicit IDs and the Ren'Py SDK remain authoritative.
  Studio does not rewrite base story scripts or automatically remap changed IDs.
  Baselines and native generation deltas expose differences in supported entries,
  not every possible change to arbitrary Ren'Py code.
- A manual review mark only applies to that exact source and current translation.
  Empty translations and entries with validation issues cannot be marked reviewed.
- Search uses exact Unicode text plus ASCII case-insensitive matching; it is not
  a full Unicode collation/linguistic search engine.

## CLI usage

```sh
renpy-studio-cli audit "/path/to/project"
renpy-studio-cli details "/path/to/project" german
renpy-studio-cli export "/path/to/project" german german.csv missing
renpy-studio-cli export-detailed "/path/to/project" german german_technical.csv missing
renpy-studio-cli import "/path/to/project" german german.csv
renpy-studio-cli import "/path/to/project" german german.csv --apply
renpy-studio-cli snapshot "/path/to/project" german
renpy-studio-cli delta "/path/to/project" german changed.csv
renpy-studio-cli sdk "/path/to/project" "/path/to/sdk" german --count
renpy-studio-cli sdk "/path/to/project" "/path/to/sdk" german --delta "/existing/export/folder"
```

## Verification and release status

The core and CLI were compiled using GCC 14 in C++23 mode with warnings enabled.
The scanner was exercised read-only against all 18 supplied language folders.
Automated test groups cover clean translator CSV prefill and sorted re-import, private export metadata, stale and concurrent edit detection, localized delimiters, parsing, exact-match translation memory, staged
edits, backups/byte preservation, CSV syntax and conflict detection, baselines,
structural safety, review invalidation, and a simulated native SDK generation
using a test script. Font tests cover literal/alias resolution, case-sensitive
paths and localized asset precedence, byte-preserving font edits and backups,
stale-file rejection, glyph codepoints including supplementary Unicode, markup
exclusion, import, role copying and style generation. The fallback OpenType
backend was exercised here; FreeType headers and wxWidgets are unavailable in
this workspace, so the FreeType preview branch and native GUI require target
OS testing. No real Ren'Py SDK was run on the supplied game.

The current workspace has no wxWidgets development headers or macOS/Windows
compiler, so native GUI compilation and runtime behavior are not verified here.
Build on the target operating system before distributing; do not treat this
source as a finished signed production binary. The C++ CLI is standalone apart
from the operating system C++ runtime.
