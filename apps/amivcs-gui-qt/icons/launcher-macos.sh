#!/bin/sh
# amivcs-gui for the shell: runs the program in the bundle next to it
exec "$(dirname "$0")/AmiVCS GUI.app/Contents/MacOS/AmiVCS GUI" "$@"
