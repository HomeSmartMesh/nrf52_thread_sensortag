#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Runs once after the dev container is created: fetches NCS into /workdir
# and installs the Python test dependencies.
set -euo pipefail

cd /workdir
if [ ! -d .west ]; then
    west init -l sensortag --mf firmware/west.yml
fi
west update --narrow -o=--depth=1
python3 -m pip install --quiet -r sensortag/requirements-dev.txt
