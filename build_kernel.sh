#!/usr/bin/env bash
set -euo pipefail

export ARCH=arm64
export PLATFORM_VERSION=13
export ANDROID_MAJOR_VERSION=t
export CONFIG_SECTION_MISMATCH_WARN_ONLY=y

PY2_BIN="$HOME/.local/share/mamba/envs/py2/bin"
GCC49_BIN="$(pwd)/buildtools/linaro-gcc-4.9/bin"
CLANG_BIN="$(pwd)/buildtools/samsung-toolchain/clang/host/linux-x86/clang-r349610-jopp/bin"
AOSP_GCC_BIN="$(pwd)/buildtools/samsung-toolchain/gcc-cfp/gcc-cfp-jopp-only/aarch64-linux-android-4.9/bin"

echo "Preparing build tools..."
./setup_repos.sh

export PATH="$CLANG_BIN:$GCC49_BIN:$AOSP_GCC_BIN:$PY2_BIN:$PATH"

MAKE_ARGS=(
  ARCH=arm64
  -j7
  CC=clang
  CLANG_TRIPLE=aarch64-linux-gnu-
  CROSS_COMPILE=aarch64-linux-android-
)

if [ "${1:-}" = "clean" ]; then
  echo "Cleaning old build..."
  make "${MAKE_ARGS[@]}" mrproper
  rm -f .config
fi

if [ ! -f .config ]; then
  echo "Generating defconfig..."
  make "${MAKE_ARGS[@]}" exynos9810-r7_defconfig
fi

echo "Building kernel..."
make "${MAKE_ARGS[@]}"
