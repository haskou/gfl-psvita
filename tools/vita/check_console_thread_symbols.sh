#!/bin/sh
# Reject a Vita ELF that will silently disable the C++ logger's worker.
set -eu
: "${VITASDK:?set VITASDK to the installed VitaSDK directory}"
[ "$#" -eq 1 ] || { echo "usage: $0 gflvn.elf" >&2; exit 2; }
symbols=$("$VITASDK/bin/arm-vita-eabi-nm" --extern-only --defined-only "$1")
printf '%s\n' "$symbols" | awk '
    $2 == "T" && $3 == "pthread_cancel" { cancel = 1 }
    $2 == "T" && $3 == "pthread_once" { once = 1 }
    END {
        if (!cancel) print "Missing linked pthread_cancel: libstdc++ disables std::thread" > "/dev/stderr"
        if (!once) print "Missing linked pthread_once: libstdc++ thread initialization is incomplete" > "/dev/stderr"
        exit !(cancel && once)
    }
'
