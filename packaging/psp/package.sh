#!/usr/bin/env bash
# Makes the PSP download from a finished build: package.sh BUILD_DIR OUT.zip
# It holds the program, its help and its licences. No game file, and none of the test menu's.
set -euo pipefail
: "${PSPDEV:?set PSPDEV to the pspdev toolchain}"
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
build=$(cd "$1" && pwd)
out=$(realpath -m "$2")

grep -q '^LBA2_TITLE_LOGO:BOOL=OFF' "$build/CMakeCache.txt" || {
    echo "configure with -DLBA2_TITLE_LOGO=OFF: the logo is 2.21's (assets/logo/README.md)" >&2
    exit 1
}
if [ -n "$(git -C "$root" status --porcelain)" ]; then
    echo "commit first: README.txt names the commit the program was built from" >&2
    exit 1
fi
version=$(sed -n 's/^LBA2_PSP_VERSION:STRING=//p' "$build/CMakeCache.txt")
commit=$(git -C "$root" rev-parse --short=12 HEAD)
grep -qa "$commit" "$build/SOURCES/lba2cc" || {
    echo "the build is not of commit $commit" >&2
    exit 1
}

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/LBA2ENG" "$work/pbp"
cd "$work/pbp"
"$PSPDEV/bin/unpack-pbp" "$build/SOURCES/EBOOT.PBP" >/dev/null
"$PSPDEV/bin/psp-strip" DATA.PSP
"$PSPDEV/bin/pack-pbp" "$work/LBA2ENG/EBOOT.PBP" PARAM.SFO ICON0.PNG NULL NULL NULL NULL DATA.PSP NULL >/dev/null

cd "$work/LBA2ENG"
sed -e "s/@VERSION@/$version/" -e "s/@COMMIT@/$commit/" "$here/README.txt" | sed 's/$/\r/' >README.txt
cp "$root/LICENSE" LICENSE.txt
{
    licences="$PSPDEV/psp/share/licenses"
    part() { printf '\n%s\n%s\n\n' "================ $1 ================" "$2"; cat "$3"; }
    echo "Licences of the libraries and the font inside this program. The program itself is under LICENSE.txt."
    part "libsmacker" "Movies. Its source, as changed here, is in LIB386/libsmacker of this program's source." "$root/LIB386/libsmacker/COPYING.txt"
    part "Zilla Slab Bold" "A menu font." "$root/assets/fonts/OFL.txt"
    part "PSPSDK" "The PSP's system interface." "$licences/pspsdk/LICENSE"
    part "newlib" "The C library." "$licences/newlib/COPYING.NEWLIB"
    part "pthread-embedded" "Threads. Source: https://github.com/pspdev/pthread-embedded" "$licences/pthread-embedded/COPYING.LIB"
} >LICENSES.txt
cd "$work"
rm -f "$out"
zip -qr -X "$out" LBA2ENG
unzip -l "$out"
