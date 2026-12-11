#!/usr/bin/env bash
# Fails when an entry point that looks up its caller through the frame pointer
# realigns its stack, the slots above the frame pointer are garbage then
set -u
funcs="malloc calloc realloc reallocarray posix_memalign aligned_alloc memalign valloc pvalloc"
if [ $# -eq 0 ]; then
    echo "usage $0 LIB..."
    exit 2
fi
status=0
for lib in "$@"; do
    if ! dump=$(objdump -d --no-show-raw-insn "$lib"); then
        echo "$lib could not be disassembled"
        status=1
        continue
    fi
    result=$(awk -v list="$funcs" '
        BEGIN { n = split(list, a, " "); for (i = 1; i <= n; i++) want["<" a[i] ">:"] = a[i] }
        /^[0-9a-f]+ </ { cur = ($2 in want) ? $2 : ""; if (cur != "") seen[cur] = 1; next }
        cur != "" && /andq?[ \t]+\$-?(0x[0-9a-f]+|[0-9]+),[ \t]*%rsp/ { bad = bad " " want[cur]; cur = "" }
        END {
            for (i = 1; i <= n; i++) if (!(("<" a[i] ">:") in seen)) missing = missing " " a[i]
            print "missing" missing
            print "bad" bad
        }' <<<"$dump")
    missing=$(sed -n 's/^missing *//p' <<<"$result")
    bad=$(sed -n 's/^bad *//p' <<<"$result")
    if [ -n "$missing" ]; then
        echo "$lib has no code for $missing"
        status=1
    fi
    if [ -n "$bad" ]; then
        echo "$lib realigns the stack in $bad"
        status=1
    fi
    if [ -z "$missing$bad" ]; then
        echo "$lib ok"
    fi
done
exit $status
