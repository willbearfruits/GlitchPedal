#!/bin/bash
set -e
cd "$(dirname "$0")"
echo "Uploading GlitchPedal to Daisy Seed via DFU..."
echo "Hold BOOT button, press RESET, then release BOOT"
sleep 2
make program-dfu
echo "Upload complete!"
