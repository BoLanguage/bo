#!/bin/bash
# Regression games for examples/18-chess.bo, listed in games.txt as NAME|CODE: each game
# runs '"examples/18-chess.bo" require untimed CODE' and its output, after the example's
# instructions, is compared with expected/NAME.out.
# usage (from bo/): examples/chess-tests/run.sh [update] [runtime]
#   no argument: replay every game and report those whose output changed
#   update:      record the current outputs as the expected ones (check them by hand first)
#   runtime:     the command that runs Bo, ./c/bo by default
D=$(dirname "$0"); mode=${1:-check}; rt=${2:-./c/bo}
mkdir -p "$D/expected"; changed=0
while IFS='|' read -r n code; do
  [ -z "$n" ] && continue
  out=$($rt -e "\"examples/18-chess.bo\" require untimed $code () DEPTH say" 2>&1 | sed '1,/^Have fun!$/d')
  if [ "$mode" = update ]; then
    printf '%s\n' "$out" > "$D/expected/$n.out"
  elif ! printf '%s\n' "$out" | cmp -s - "$D/expected/$n.out"; then
    echo "$n: DIFFERENT"; changed=1
  fi
done < "$D/games.txt"
if [ "$mode" = update ]; then echo "Recorded $(ls "$D/expected" | wc -l) expected outputs."
elif [ $changed = 0 ]; then echo "All games unchanged."; fi
exit $changed
