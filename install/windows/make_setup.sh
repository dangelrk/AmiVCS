#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Ronny Krueger
# Baut den Windows-Installer build/release/AmiVCS-Setup-<version>.exe.
# In der Git-Bash, nach "make pc" und "make qt" (docs/BUILD.md), mit dem
# Qt- und MinGW-bin im PATH.
#   ISCC        Inno-Setup-Compiler (Vorgabe: C:\Program Files\Inno Setup)
#   CURL_LICENSE  COPYING der eingebundenen libcurl
#   QT_LICENSE  Lizenztexte von Qt (Vorgabe: C:\Qt\Licenses\LICENSE)
set -eu
cd "$(dirname "$0")/../.."
ISCC=${ISCC:-"/c/Program Files/Inno Setup/ISCC.exe"}
QT_LICENSE=${QT_LICENSE:-/c/Qt/Licenses/LICENSE}
: "${CURL_LICENSE:?CURL_LICENSE=<curl-Quellen>/COPYING angeben}"
VERSION=$(sed -n 's/^#define AC_VERSION *"\([^"]*\)".*/\1/p' core/libcloudcore/include/cloudcore/version.h)
[ -n "$VERSION" ] || { echo "Version nicht gefunden" >&2; exit 1; }
[ -f "$ISCC" ] || { echo "ISCC nicht gefunden: $ISCC" >&2; exit 1; }
MINGW=$(dirname "$(dirname "$(command -v g++)")")

S=build/setup
rm -rf "$S"
mkdir -p "$S/gui" "$S/cli" "$S/docs" "$S/licenses" build/release
cp bin/pc/amivcs-gui.exe "$S/gui/"
cp bin/pc/amivcs.exe config-examples/config.example "$S/cli/"
cp docs/user/*.html "$S/docs/"
cp apps/amivcs-gui-qt/icons/amivcs-gui.ico "$S/amivcs.ico"
cp LICENSE "$S/licenses/LICENSE.txt"
cp core/THIRD-PARTY-NOTICES.txt "$S/licenses/"
cp "$QT_LICENSE" "$S/licenses/Qt-LICENSE.txt"
cp "$CURL_LICENSE" "$S/licenses/curl-COPYING.txt"
cp "$MINGW/licenses/gcc/COPYING3" "$S/licenses/GCC-COPYING3.txt"
cp "$MINGW/licenses/gcc/COPYING.RUNTIME" "$S/licenses/GCC-COPYING.RUNTIME.txt"
# Widgets zeichnen ohne OpenGL/Direct3D-Compiler: spart etwa 25 MB
windeployqt --release --no-translations --no-opengl-sw --no-system-d3d-compiler \
    "$S/gui/amivcs-gui.exe" >/dev/null

"$ISCC" -q "-dAppVer=$VERSION" "-dStage=$(cygpath -w "$PWD/$S")" \
    "-o$(cygpath -w "$PWD/build/release")" "$(cygpath -w "$PWD/install/windows/AmiVCS.iss")"
ls -l "build/release/AmiVCS-Setup-$VERSION.exe"
