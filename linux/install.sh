#!/bin/sh
# Run as root, from this directory, after building the UI (cd ../web-ui && npm ci && npm run build).
# Usage: install.sh [usbip-host usbip-busid]
set -eu
cd "$(dirname "$0")"
UI=${UI:-../web-ui/dist}
[ -f "$UI/index.html" ] || { echo "UI not built: $UI" >&2; exit 1; }
for p in python3-aiohttp ffmpeg; do
  dpkg -s "$p" >/dev/null 2>&1 || DEBIAN_FRONTEND=noninteractive apt-get install -y -q "$p"
done
install -d /opt/ptzd
install -m 755 ptzd.py /opt/ptzd/ptzd.py
rm -rf /opt/ptzd/ui && cp -r "$UI" /opt/ptzd/ui && chmod -R a+rX /opt/ptzd/ui
[ -f /etc/ptzd.env ] || (umask 077; echo "PTZ_TOKEN=$(python3 -c 'import secrets;print(secrets.token_urlsafe(18))')" > /etc/ptzd.env)
install -m 644 ptzd.service /etc/systemd/system/
units=ptzd
if [ $# -eq 2 ]; then
  printf 'USBIP_HOST=%s\nUSBIP_BUSID=%s\n' "$1" "$2" > /etc/ptz-usbip.env
  install -m 644 ptz-usbip.service /etc/systemd/system/
  units="$units ptz-usbip"
fi
systemctl daemon-reload
systemctl enable -q $units
systemctl restart $units
echo "Access key: sudo cat /etc/ptzd.env"
