#!/bin/bash
set -e
cd "$(dirname "$0")"
echo "Building and uploading GlitchPedal..."
make clean
make -j$(nproc)
echo "Hold BOOT button, press RESET, then release BOOT"
sleep 2
make program-dfu
echo "Done!"
