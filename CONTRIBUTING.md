# Contributing to Niveleer

Thank you for helping. Bug reports, ideas, documentation and code are all welcome.

## Rules

1. Read [docs/LEGAL.md](docs/LEGAL.md). The clean-room rules are mandatory: do not use a
   commercial CAD product as a reference, and do not copy third-party code, icons or
   trademarks.
2. Sign off every commit (`git commit -s`), following the Developer Certificate of Origin:
   https://developercertificate.org/.
3. C++20, formatted with `.clang-format`. The core libraries (`libs/`) must not depend on
   the Qt GUI.
4. New modelling features register through `FeatureRegistry`, the same path plugins use.
5. Every feature needs a geometric test that checks the volume, the area or the topology counts.
6. Follow the UI principles in [docs/ROADMAP.md](docs/ROADMAP.md): everything can be done
   with the mouse, and every command works on the current selection.
7. Every size parameter shows what it measures: a drawing beside its field, a drag arrow
   and a live preview.
8. Every feature type has a `CommandDescriptor` (built-in ones in
   `libs/assist/src/builtin_descriptors.cpp`), so AI assistants learn its parameters
   ([docs/ai.md](docs/ai.md)). A test fails when one is missing.

The working checklists for these rules, which coding assistants load on their own, are in
[.claude/skills/](.claude/skills/README.md).

## Before sending a change

```powershell
scripts\dev.bat cmake --build --preset windows-msvc
scripts\dev.bat ctest --preset windows-msvc      # unit, geometry and regression tests
build\windows-msvc\bin\niveleer.exe --smoke-test # drives the real UI; exit code = failures
```

`NIVELEER_SMOKE_SHOTS=<folder>` makes the self-test save screenshots.
`NIVELEER_REGRESSION_WRITE=1` rewrites the reference volumes in `examples/regression`;
use it only when a change in volume is intended. The self-test and the demos use their own
settings, so they do not touch yours.

## Translations

User-visible strings go through `tr()`. The Russian translation is `app/i18n/modeler_ru.ts`:

```powershell
perl scripts/ts_missing.pl app/i18n/modeler_ru.ts app/src/*.cpp   # untranslated strings
perl scripts/ts_merge.pl app/i18n/modeler_ru.ts new.tsv           # add "context<TAB>source<TAB>translation" lines
```

`NIVELEER_LANG=en` or `NIVELEER_LANG=ru` starts the app in that language, whatever the settings say.
