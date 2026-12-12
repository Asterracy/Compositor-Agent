#!/bin/bash
# User-local, versioned installation. No profile edits or privilege escalation.
set -euo pipefail
umask 077
version=2.0.0-beta.1
action=${1:-install}
root=${COMPOSITOR_HOME:-"$HOME/.local/share/compositor-agent"}
dest="$root/$version"
base="https://github.com/Asterracy/Compositor-Agent/releases/download/v$version"
asset="Compositor-Agent-$version-macos-arm64.tar.gz"
fail() { printf '%s\n' "$*" >&2; exit 1; }
[[ $(uname -s) == Darwin && $(uname -m) == arm64 ]] || fail "Requires a native Apple silicon shell."
[[ $(sw_vers -productVersion | cut -d. -f1) -ge 26 ]] || fail "Requires macOS 26 or newer."
[[ "$root" == /* && "$root" != / && ! -L "$root" && ! -L "$dest" ]] || fail "Use a dedicated absolute install directory."
case "$action" in install|verify|uninstall) ;; *) fail "Usage: install.sh [install|verify|uninstall] [local-asset-folder]" ;; esac
mkdir -p "$root"
lock="$root/.$version.lock"
mkdir "$lock" || fail "Another operation is active. Check the lock before retrying."
tmp=
cleanup() {
    if [[ -n "$tmp" && "$tmp" == "$root"/.staging.* ]]; then rm -rf -- "$tmp"; fi
    rmdir "$lock"
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP
verify() {
    [[ -f "$1/inventory.json" && ! -L "$1/inventory.json" && -x "$1/compositor" ]] || fail "Incomplete package."
    "$1/compositor" verify
    "$1/compositor" version | grep -Fq "\"$version\"" || fail "Version mismatch."
}
case "$action" in
    verify) verify "$dest" ;;
    uninstall)
        verify "$dest"
        tmp=$(mktemp -d "$root/.staging.XXXXXXXX")
        mv "$dest" "$tmp/retired"
        printf 'Removed %s\n' "$dest"
        ;;
    install)
        [[ ! -e "$dest" ]] || fail "Already installed. Use verify or choose a separate COMPOSITOR_HOME."
        tmp=$(mktemp -d "$root/.staging.XXXXXXXX")
        for name in SHA256SUMS "$asset"; do
            if [[ -n ${2:-} ]]; then
                cp "$2/$name" "$tmp/$name"
            else
                curl --proto '=https' --proto-redir '=https' -fsSL --retry 3 "$base/$name" -o "$tmp/$name"
            fi
        done
        expected=$(awk -v f="$asset" '$2==f {print $1}' "$tmp/SHA256SUMS")
        actual=$(shasum -a 256 "$tmp/$asset" | awk '{print $1}')
        [[ "$expected" == "$actual" ]] || fail "SHA-256 mismatch."
        mkdir "$tmp/package"
        tar -xzf "$tmp/$asset" -C "$tmp/package"
        verify "$tmp/package"
        "$tmp/package/compositor" doctor
        [[ ! -e "$dest" && ! -L "$dest" ]] || fail "Destination appeared."
        mv -n "$tmp/package" "$dest"
        [[ ! -e "$tmp/package" ]] || fail "Publication failed."
        printf 'Installed %s/compositor\n' "$dest"
        ;;
esac
