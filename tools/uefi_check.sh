#!/bin/sh
# uefi_check.sh — T13, extended by T58: verify the UEFI target end to end,
# exactly the verification documented in docs/testing.md (layer 2):
#   1. build the compiler (./build.sh) and compile the sample to a .efi,
#   2. boot it in QEMU+OVMF as EFI/BOOT/BOOTX64.EFI on a virtual FAT drive,
#   3. pmemsave the sample's fixed result addresses,
#   4. compare the bytes with the expected values recorded next to the
#      sample (tests/uefi_main.pomeha header comment),
#   5. exit nonzero on any mismatch (build, boot or bytes).
# Serial log is captured for diagnosis only (build/tests/uefi_serial.log).
# OVMF and QEMU are test-only infrastructure (docs/testing.md); set
# OVMF_FD to the firmware path if it is not in the usual locations.

set -u

# All paths below are docs/testing.md paths relative to the repo root.
cd "$(dirname "$0")/.." || exit 1

IMAGE=build/tests/uefi_main.efi
FATDIR=build/tests/uefi
SERIAL=build/tests/uefi_serial.log
DUMP=build/tests/uefi_result.bin
EXPECTED=build/tests/uefi_expected.bin
ARGS_DUMP=build/tests/uefi_args.bin
ARGS_EXPECTED=build/tests/uefi_args_expected.bin
ALIGN_DUMP=build/tests/uefi_align.bin
ALIGN_EXPECTED=build/tests/uefi_align_expected.bin
RESULT_ADDR=0x1000000                     # fixed guest address (see sample)
RESULT_BYTES='\052\000\000\000\000\000\000\000'   # u64 42, little-endian
ARGS_ADDR=0x1000040                       # stack-argument call result (see sample)
ARGS_BYTES='\261\313\164\000\000\000\000\000'     # u64 7654321, little-endian
ALIGN_ADDR=0x1000080                      # composite alignment case (see sample)
ALIGN_BYTES='\051\003\000\000\000\000\000\000'    # u64 809, little-endian

fail() {
    echo "uefi_check: FAIL: $1" >&2
    exit 1
}

# Exit 77 = skipped (the ai/ workflow reports it as "NOT VERIFIED", not as a pass).
# Set UEFI_REQUIRED=1 to make a missing QEMU or OVMF a failure instead.
skip() {
    if [ "${UEFI_REQUIRED:-0}" = 1 ]; then
        fail "$1"
    fi
    echo "uefi_check: SKIPPED: $1" >&2
    exit 77
}

# OVMF firmware: OVMF_FD overrides, else the first of the usual locations
# (docs/testing.md boots with -bios OVMF.fd).
OVMF=${OVMF_FD:-}
if [ -z "$OVMF" ]; then
    for f in OVMF.fd /usr/share/edk2/x64/OVMF.4m.fd /usr/share/edk2/x64/OVMF.fd \
             /usr/share/edk2/x64/OVMF_CODE.4m.fd /usr/share/edk2/x64/OVMF_CODE.fd \
             /usr/share/OVMF/OVMF.fd /usr/share/ovmf/OVMF.fd \
             /usr/share/OVMF/OVMF_CODE.fd /usr/share/qemu/OVMF.fd \
             /usr/share/edk2-ovmf/x64/OVMF.fd; do
        if [ -f "$f" ]; then
            OVMF=$f
            break
        fi
    done
fi
if [ -z "$OVMF" ] || [ ! -f "$OVMF" ]; then
    skip "OVMF firmware not found; set OVMF_FD=/path/to/OVMF.fd"
fi
command -v qemu-system-x86_64 >/dev/null 2>&1 ||
    skip "qemu-system-x86_64 not found"

# Build the compiler, then the image; both must succeed.
./build.sh || fail "build.sh failed"
mkdir -p build/tests || fail "cannot create build/tests"
./build/pomeha --target uefi tests/uefi_main.pomeha -o "$IMAGE" ||
    fail "compiler failed on tests/uefi_main.pomeha"

# Boot setup: image as EFI/BOOT/BOOTX64.EFI (docs/testing.md).
rm -rf "$FATDIR"
mkdir -p "$FATDIR/EFI/BOOT" || fail "cannot create $FATDIR/EFI/BOOT"
cp "$IMAGE" "$FATDIR/EFI/BOOT/BOOTX64.EFI" || fail "cannot copy image"
printf "$RESULT_BYTES" > "$EXPECTED" || fail "cannot write $EXPECTED"
printf "$ARGS_BYTES" > "$ARGS_EXPECTED" || fail "cannot write $ARGS_EXPECTED"
printf "$ALIGN_BYTES" > "$ALIGN_EXPECTED" || fail "cannot write $ALIGN_EXPECTED"
rm -f "$DUMP" "$ARGS_DUMP" "$ALIGN_DUMP"

# Boot and poll: pmemsave all three result addresses once per second; stop
# as soon as every dump matches its expected bytes, otherwise give the
# guest the full timeout, then stop.
{
    i=0
    while [ $i -lt 60 ]; do
        printf 'pmemsave %s 8 %s\n' "$RESULT_ADDR" "$DUMP"
        printf 'pmemsave %s 8 %s\n' "$ARGS_ADDR" "$ARGS_DUMP"
        printf 'pmemsave %s 8 %s\n' "$ALIGN_ADDR" "$ALIGN_DUMP"
        sleep 1
        if [ -f "$DUMP" ] && cmp -s "$EXPECTED" "$DUMP" &&
           [ -f "$ARGS_DUMP" ] && cmp -s "$ARGS_EXPECTED" "$ARGS_DUMP" &&
           [ -f "$ALIGN_DUMP" ] && cmp -s "$ALIGN_EXPECTED" "$ALIGN_DUMP"; then
            break
        fi
        i=$((i + 1))
    done
    printf 'stop\nquit\n'
} | qemu-system-x86_64 -bios "$OVMF" \
    -drive format=raw,file=fat:rw:$FATDIR \
    -serial file:$SERIAL \
    -monitor stdio -display none >/dev/null || fail "qemu failed"

# Final comparison against the stopped VM's memory.
cmp -s "$EXPECTED" "$DUMP" ||
    fail "result mismatch at $RESULT_ADDR (diagnosis: $SERIAL)"
cmp -s "$ARGS_EXPECTED" "$ARGS_DUMP" ||
    fail "result mismatch at $ARGS_ADDR (diagnosis: $SERIAL)"
cmp -s "$ALIGN_EXPECTED" "$ALIGN_DUMP" ||
    fail "result mismatch at $ALIGN_ADDR (diagnosis: $SERIAL)"
echo "uefi_check: PASS"
