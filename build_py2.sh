#!/usr/bin/env bash
set -euo pipefail

export PATH="$HOME/.local/share/mamba/envs/py2/bin:$PATH"
python --version
exec ./build_kernel.sh "${@:-clean}"
