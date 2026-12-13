# EChat 0.12.0-dev1 — cumulative development checkpoint

Base: recovered client v0.11.0 archive, plus Modular DEV1 overlay and Simplified Chinese PR #1 (public commit `12d42a47c4ee01cf94301486dfce03a87daa6731`, merged at `843cad0f9dff4d29c0eebf611cd139b482a0beb0`). The original contributor translations were reconstructed from the fetched upstream catalog as source/translation pairs, not as byte-identical XML. This is a source checkpoint, not a validated release. Wire v6, crypto and database behavior are retained. The Python Internet relay DEV9 is bundled separately; its adapter is not implemented.

## Modules
- `src/app/Appearance`: existing global dark theme extracted from main.cpp, optional QSS override.
- `src/app/Localization`: locale selection, translator lifetime, automatic discovery of built-in catalog resources.
- `src/app/PluginRegistry`: API v1 discovery of explicitly installed local data plugins.
- `src/app/ExtensionMenu`: same settings and diagnostics in Light and Full.

## Localization
Italian is the original source language; English, Spanish and Simplified Chinese each contain 203 EChat entries (165 upstream keys and 38 additional keys), plus eight new settings labels. All 165 original Chinese translation values are retained. Some old entries no longer have call sites. Translation coverage is not exhaustive; untranslated strings retain Italian fallback. The Italian catalog translates the new English-source menu context. Native speaker review and UI verification pending. Qt widgets' standard buttons use installed Qt translations if present. Some code outside the existing catalog (e.g. CLI) may still be untranslated.

Settings > Language: change, then restart. CLI override `--language=en`, `--language=es`, `--language=it`, `--language=zh_Hans`, `--language=system`. On unsupported system locales the application selects English; Italian remains the source fallback for missing strings. To add a built-in locale, copy `translations/echat_en.ts`, update the locale and translation values with Qt Linguist; save as `echat_<locale>.ts`. CMake discovers catalogs by filename and the application discovers embedded QM catalogs, no new C++ language registration required. Use canonical locale identifiers such as `fr`, `de`, `pt_BR`; for new languages, menu labels default to locale codes. The menu's check mark reflects the saved selection, not the transient command-line override.

## Plugin manifest API 1
Local directory: `QStandardPaths::AppLocalDataLocation/plugins`. On Linux this is normally `~/.local/share/EasyChat/EChat/plugins`; on Windows normally `%LOCALAPPDATA%/EasyChat/EChat/plugins`. Platform-specific Qt paths can differ. One folder per plugin, with `plugin.json` and one asset. Theme example: copy `examples/plugins/contrast/` into that directory, restart, select the theme in Settings > Theme plugin, restart again. The base app applies global QSS plus selected plugin QSS. Individual widgets can still have higher-priority styles; a complete theme-token migration is future work.

Language plugin example:
```json
{"api":1,"id":"community.fr","name":"Français","kind":"language","locale":"fr","file":"echat_fr.qm"}
```
Generate the `.qm` using `lrelease` from a translated `.ts` catalog. Select it explicitly from Settings > Language and restart. External packs never auto-activate based on OS language. Recovery: `EChat --safe-mode` ignores all external packs without changing stored preferences.

Validation rejects unsupported manifest versions, duplicate IDs and locales, collisions with bundled locales, path traversal, linked plugin directories/files, missing files, unexpected extensions, and oversized manifests/assets. The registry does not establish trust or validate the complete internal QSS/QM format. A malformed QM can fail on activation and fall back to source language. Only install trusted local packs; QSS may refer to local assets and translations can change displayed text. No executable code, DLL, Python/JS, automatic network loading, or sandbox promise. Security-critical operations stay in the core. Native transport plugins and a stable ABI are explicitly deferred.

## Validation and building
`cmake -S . -B build -DECHAT_BUILD_TESTS=ON`
`cmake --build build --config Release`
`ctest --test-dir build -C Release --output-on-failure`
The C++ plugin self-test and existing crypto/reliability tests are registered with CTest. Qt 6.8, Qt LinguistTools, libsodium, compiler and other original project dependencies are required. No C++ compilation was possible in the packaging environment. Test both GUI modes and all locales, restart selection, malformed packs and safe-mode, and Bluetooth/LAN routing on Windows and Fedora before release. The source verification script checks catalogs, critical unchanged files and the bundled relay structure; it does not replace C++ compilation or hardware tests.
