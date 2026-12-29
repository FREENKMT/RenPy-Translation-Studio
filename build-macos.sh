#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
if ! command -v cmake >/dev/null 2>&1 || ! command -v wx-config >/dev/null 2>&1; then
  echo "Install the dependencies first: brew install cmake wxwidgets freetype"
  echo "If already installed, ensure cmake and wx-config are on PATH."
  exit 1
fi
ft_prefix=""
if command -v brew >/dev/null 2>&1 && brew --prefix freetype >/dev/null 2>&1; then
  candidate="$(brew --prefix freetype)"
  if [[ -d "$candidate/include/freetype2" ]]; then ft_prefix="$candidate"; fi
fi
if [[ -n "$ft_prefix" ]]; then
  cmake -S . -B build/macos -DCMAKE_BUILD_TYPE=Release -DwxWidgets_CONFIG_EXECUTABLE="$(command -v wx-config)" "-DCMAKE_PREFIX_PATH=$ft_prefix" "-DFREETYPE_ROOT=$ft_prefix"
else
  cmake -S . -B build/macos -DCMAKE_BUILD_TYPE=Release -DwxWidgets_CONFIG_EXECUTABLE="$(command -v wx-config)"
fi
cmake --build build/macos --parallel
ctest --test-dir build/macos --output-on-failure
echo "App: build/macos/RenPyTranslationStudio.app"
