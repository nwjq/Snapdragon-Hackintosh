#!/bin/bash
# The image builder copies two Cryptex trees into Preboot. A restrictive
# preparation umask can leave both roots searchable only by root.
set -eu
p=/System/Volumes/Preboot/Cryptexes
case "${1:-}" in
  '') ;;
  --repair)
    [[ "$(id -u)" == 0 && "$(sw_vers -buildVersion)" == 26C62 ]] || exit 2
    sysctl -n kern.bootargs | grep -q 'x1e-native-metal=1' || exit 2
    for tree in "$p/App" "$p/OS"; do
      [[ -d "$tree/System" && ! -L "$tree" && "$(stat -f %u "$tree")" == 0 ]] || exit 2
      case "$(stat -f %Lp "$tree")" in
        700|755) ;;
        *) echo "Unexpected permissions on $tree" >&2; exit 2 ;;
      esac
    done
    chmod 0755 "$p/App" "$p/OS"
    ;;
  *) echo "Usage: $0 [--repair]" >&2; exit 2 ;;
esac
for tree in "$p/App" "$p/OS"; do
  [[ -x "$tree/System" && -r "$tree/System" ]] || { echo "Inaccessible: $tree/System" >&2; exit 1; }
  stat -f '%Sp %N' "$tree"
done
test -x /Applications/Safari.app/Contents/MacOS/Safari
echo "Safari executable is accessible"
