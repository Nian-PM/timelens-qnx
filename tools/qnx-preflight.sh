#!/bin/sh
# Read-only prerequisite inventory. No build, install, authentication, fake
# headers, emulation fallback, or claims that QNX has run.
# Exit status is a bitmask:
#   1 = qcc absent from PATH
#   2 = QNX_HOST unset or not an existing directory
#   4 = QNX_TARGET unset/invalid or real sys/neutrino.h absent
#   8 = unsupported/unknown host family or CPU architecture
#   16 = make absent from PATH
# Zero means these prerequisites are present, NOT that a build will succeed.
set -u

tl_status=0
tl_qcc=$(command -v qcc 2>/dev/null || :)
tl_make=$(command -v make 2>/dev/null || :)
tl_os=$(uname -s 2>/dev/null || printf '%s' unknown)
tl_cpu=$(uname -m 2>/dev/null || printf '%s' unknown)
tl_host=${QNX_HOST-}
tl_target=${QNX_TARGET-}

printf '%s\n' 'TimeLens QNX preflight (read-only)'
printf 'host_os=%s\nhost_cpu=%s\n' "$tl_os" "$tl_cpu"
if [ -n "$tl_qcc" ]; then
    printf 'qcc=PRESENT path=%s\n' "$tl_qcc"
else
    printf '%s\n' 'qcc=MISSING'
    tl_status=$((tl_status | 1))
fi
if [ -n "$tl_host" ] && [ -d "$tl_host" ]; then
    printf 'QNX_HOST=PRESENT path=%s\n' "$tl_host"
else
    printf '%s\n' 'QNX_HOST=MISSING_OR_INVALID'
    tl_status=$((tl_status | 2))
fi
if [ -n "$tl_target" ] && [ -d "$tl_target" ] &&
   [ -f "$tl_target/usr/include/sys/neutrino.h" ]; then
    printf 'QNX_TARGET=PRESENT path=%s\n' "$tl_target"
    printf '%s\n' 'qnx_neutrino_header=PRESENT'
else
    printf '%s\n' 'QNX_TARGET=MISSING_OR_INVALID' 'qnx_neutrino_header=NOT_CONFIRMED'
    tl_status=$((tl_status | 4))
fi
if [ -n "$tl_make" ]; then
    printf 'make=PRESENT path=%s\n' "$tl_make"
else
    printf '%s\n' 'make=MISSING'
    tl_status=$((tl_status | 16))
fi
case "$tl_os" in
    Linux|MINGW*|MSYS*|CYGWIN*) tl_os_family_ok=1 ;;
    *) tl_os_family_ok=0 ;;
esac
case "$tl_cpu" in
    x86_64|amd64|AMD64) tl_cpu_ok=1 ;;
    *) tl_cpu_ok=0 ;;
esac
if [ "$tl_os_family_ok" -eq 1 ] && [ "$tl_cpu_ok" -eq 1 ]; then
    printf '%s\n' 'host_family=ELIGIBLE_FAMILY (exact OS release not checked)'
else
    printf '%s\n' 'host_family=UNSUPPORTED_OR_UNKNOWN_FOR_OFFICIAL_SDP8'
    tl_status=$((tl_status | 8))
fi
printf '%s\n' 'qnx_license=UNVERIFIED' 'qnx_compile=UNVERIFIED' 'qnx_runtime=UNVERIFIED'
printf 'exit_mask=%s\n' "$tl_status"
exit "$tl_status"
