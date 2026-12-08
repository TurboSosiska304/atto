#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

cat <<'EOF'
usb-tether-check: manual real-hardware procedure (no automated pass)

Target: ThinkPad X1 Carbon Gen6 + Pixel 7 Pro (18d1:4eeb, CDC-NCM).

1. Build and boot atto from USB on the X1 Carbon Gen 6.
2. Connect the Pixel 7 Pro and enable:
   Settings -> Network & internet -> Hotspot & tethering -> USB tethering.
3. Watch serial log for:
   - atto: usb cdc ncm ...
   - atto: usb net usb0 mac=...
4. In the atto shell:
   dhcp usb0
   ping <gateway-ip>
   nslookup example.com
5. Collect on failure:
   - full serial log (descriptor dump, NTB errors, endpoint state)
   - phone USB mode / Android version
   - Linux comparison: lsusb -v for 18d1:4eeb, whether cdc_ncm binds

This script does not claim success; real-hardware validation is pending.
EOF

exit 2
