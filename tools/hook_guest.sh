#!/bin/sh
# Replace single guest functions when linking, without translating the module again:
#   hook_guest.sh <module> <module.o> <list> <out.o>
# A line of the list is "H(<module>, <address>, ...)". In the new object the function is the weak symbol <module>_<address>, which
# every caller and table now names, and the translated code is <module>_<address>_orig. Define <module>_<address> in the runtime.
set -e
m=$1 in=$2 list=$3 out=$4
B=${VITASDK:-$HOME/vitasdk}/bin/arm-vita-eabi
want=$(sed -n "s/^H($m, *\([0-9A-F]\{8\}\),.*/\1/p" "$list" | sort -u)
[ -n "$want" ] || exit 0
echo "$want" > "$out.want"
"$B-readelf" -SW "$in" | sed -n 's/^ *\[ *\([0-9]*\)\] \(\S*\).*/\1 \2/p' > "$out.sec"
"$B-readelf" -sW "$in" | awk -v m="$m" -v want="$out.want" -v sec="$out.sec" '
    BEGIN { while ((getline w < want) > 0) need["loc_" w] = w; while ((getline l < sec) > 0) { split(l, a, " "); name[a[1]] = a[2] } }
    $4 == "FUNC" && $8 in need { w = need[$8]; delete need[$8]; s = m "_" w
        print "--redefine-sym " $8 "=" s; print "--globalize-symbol=" s; print "--weaken-symbol=" s
        print "--add-symbol " s "_orig=" name[$7] ":0x" $2 ",global,function" }
    END { for (i in need) { print "hook_guest: no " i " in " m > "/dev/stderr"; bad = 1 } exit bad }' > "$out.args"
"$B-objcopy" @"$out.args" "$in" "$out"
rm -f "$out.want" "$out.sec"
echo "link: $m, $(echo "$want" | wc -l) functions replaced" >&2
