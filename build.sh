#!/bin/bash
set -e
cd "$(dirname "$0")"
echo "Building GlitchPedal..."
make clean
make -j$(nproc)
echo "Build successful!"
