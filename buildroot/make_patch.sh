#!/bin/sh
# Compares an unchanged Buildroot directory with the one used for this project
# and writes the difference as a patch. Neither directory is changed.
#
#     ./make_patch.sh <unchanged buildroot> <our buildroot> <patch file>
#
# Only the directories with build instructions are compared, so output, dl and
# anything else in the Buildroot directory cannot get into the patch.
DIRS="board configs package"

if [ $# -ne 3 ] || [ ! -d "$1/package" ] || [ ! -d "$2/package" ]; then
	echo "Usage: $0 <unchanged buildroot> <our buildroot> <patch file>" >&2
	exit 1
fi

work=$(mktemp -d) || exit 1
trap 'rm -rf "$work"' EXIT
repo="$work/repo"

# Copies the compared directories of one Buildroot into the temporary
# repository. wpa_supplicant.conf is left out because it can hold a password.
take() {
	for dir in $DIRS; do
		rm -rf "${repo:?}/$dir"
		cp -a "$1/$dir" "$repo/" || return 1
	done
	find "$repo" -name wpa_supplicant.conf -delete
	git -C "$repo" add -A -f .
}

git init -q "$repo" &&
git -C "$repo" config core.autocrlf false &&
take "$1" &&
git -C "$repo" -c user.name=x -c user.email=x@localhost commit -q -m base &&
take "$2" &&
git -C "$repo" diff --cached --binary > "$work/patch" || exit 1

if [ ! -s "$work/patch" ]; then
	echo "The two directories have no differences." >&2
	exit 1
fi

# Wi-Fi settings can also be in other files, such as etc/network/interfaces.
if grep -n -i -E 'psk|wpa-pass|wep-key' "$work/patch"; then
	echo "Not written: the lines above look like a Wi-Fi password." >&2
	exit 1
fi

if grep -n 'BR2_TARGET_GENERIC_ROOT_PASSWD="..*"' "$work/patch"; then
	echo "Note: the patch shows the root password of the board." >&2
fi

cp "$work/patch" "$3" || exit 1
echo "Wrote $3 with these files:"
git -C "$repo" diff --cached --stat=120
