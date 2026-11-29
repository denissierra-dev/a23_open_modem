#!/bin/bash
set -euo pipefail
BASE="/home/denissierra/.gemini/antigravity/scratch/a23_mm_radio/aospless"
OBJS="$BASE/objs"
LLD="$(find "$HOME/.rustup/toolchains/nightly-2024-06-01-x86_64-unknown-linux-gnu" -name rust-lld | head -n 1)"

ARGS=()
for a in "$@"; do
    case "$a" in
        -Wl,*)
            IFS=',' read -ra parts <<< "${a#-Wl,}"
            for p in "${parts[@]}"; do
                ARGS+=("$p")
            done
            ;;
        -nodefaultlibs|-fuse-ld=*|-target|-mcpu=*|-march=*|-lc|-ldl|-lm|-llog|-lgcc|-lunwind) ;;
        *) ARGS+=("$a") ;;
    esac
done

exec "$LLD" -flavor gnu \
    -dynamic-linker /system/bin/linker64 \
    -z noexecstack -z relro -z now -z separate-code -z max-page-size=4096 \
    --eh-frame-hdr --hash-style=gnu --as-needed \
    "$OBJS/crtbegin_dynamic.o" \
    "${ARGS[@]}" \
    "$OBJS/libclang_rt.builtins-aarch64-android.a" \
    "$OBJS/libbinder_ndk.system.so" \
    "$OBJS/liblog.vendor.so" \
    "$OBJS/libc.vendor.so" \
    "$OBJS/libm.vendor.so" \
    "$OBJS/libdl.vendor.so" \
    "$OBJS/crtend.o"
