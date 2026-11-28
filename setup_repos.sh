#!/usr/bin/env bash
set -euo pipefail

tools_root="buildtools"
toolchains_branch="toolchains"

RED=""
GREEN=""
YELLOW=""
POWDER_BLUE=""
RESET=""

if [ -n "${TERM:-}" ] && [ "$TERM" != "dumb" ] && command -v tput >/dev/null 2>&1; then
    RED=$(tput setaf 1 2>/dev/null || true)
    GREEN=$(tput setaf 2 2>/dev/null || true)
    YELLOW=$(tput setaf 3 2>/dev/null || true)
    POWDER_BLUE=$(tput setaf 153 2>/dev/null || true)
    RESET=$(tput sgr0 2>/dev/null || true)
fi

print_error()   { printf "%s%s%s\n" "$RED" "$*" "$RESET" >&2; }
print_warning() { printf "%s%s%s\n" "$YELLOW" "$*" "$RESET"; }
print_success() { printf "%s%s%s\n" "$GREEN" "$*" "$RESET"; }
print_info()    { printf "%s%s%s\n" "$POWDER_BLUE" "$*" "$RESET"; }
print_header()  { printf "%s%s%s\n" "$GREEN" "$*" "$RESET"; }

sync_toolchain_from_branch() {
    local tc_name="$1"
    local src_path="toolchains/$tc_name"
    local dst_path="$tools_root/$tc_name"

    if [ -d "$dst_path" ] && [ -n "$(ls -A "$dst_path" 2>/dev/null)" ]; then
        print_info "$tc_name - already present in $tools_root, skipping extraction."
        return 0
    fi

    rm -rf "$dst_path"
    mkdir -p "$dst_path"

    if git rev-parse --verify "$toolchains_branch" >/dev/null 2>&1; then
        print_info "Extracting $tc_name from local branch '$toolchains_branch'..."
        git archive "$toolchains_branch" "$src_path" | tar -x --strip-components=2 -C "$dst_path"
    else
        print_warning "Local branch '$toolchains_branch' not found; fetching from origin..."
        git fetch origin "$toolchains_branch":"$toolchains_branch"
        git archive "$toolchains_branch" "$src_path" | tar -x --strip-components=2 -C "$dst_path"
    fi

    print_success "$tc_name - ready at $dst_path."
}

setup_bakasu() {
    print_header "Checking and updating BakaSU..."
    if [ -d "BakaSU/.git" ]; then
        print_info "BakaSU directory exists, updating..."
        git -C BakaSU pull --ff-only
    else
        curl -LSs "https://raw.githubusercontent.com/Baka-SU/BakaSU/main/kernel/setup.sh" | bash
    fi
}

mkdir -p "$tools_root"
print_header "Preparing toolchains from '$toolchains_branch' branch..."

sync_toolchain_from_branch "linaro-gcc-4.9"
sync_toolchain_from_branch "samsung-toolchain"

patch_preinit_runner_target() {
    local mk_file="KernelSU/kernel/tools/code_generation/preinit_runner/preinit_runner.mk"
    [ -f "$mk_file" ] || return 0

    if grep -q -- "--target=aarch64-linux-android" "$mk_file"; then
        print_info "preinit_runner.mk already has --target=aarch64-linux-android."
        return 0
    fi

    python3 - "$mk_file" <<'INNER_PY'
import sys
path = sys.argv[1]
with open(path, "r", encoding="utf-8") as fh:
    content = fh.read()
old = "KSU_RUNNER_CFLAGS := $(CLANG_FLAGS) -std=gnu11 -Os -Wall \\"
new = "KSU_RUNNER_CFLAGS := $(CLANG_FLAGS) --target=aarch64-linux-android -std=gnu11 -Os -Wall \\"
assert old in content, "KSU_RUNNER_CFLAGS line not found in preinit_runner.mk"
with open(path, "w", encoding="utf-8") as fh:
    fh.write(content.replace(old, new, 1))
INNER_PY
    print_success "Patched $mk_file with --target=aarch64-linux-android."
}

setup_bakasu
patch_preinit_runner_target
