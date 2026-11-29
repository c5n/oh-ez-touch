#!/bin/bash
# Install devmgr and mqttviz as read-only systemd services on a Debian host.
# Run as root from /opt/oheztouch (the tree holding devmgr/, mqttviz/, deploy/).
set -euo pipefail
cd "$(dirname "$0")/.."
for u in devmgr mqttviz; do
    id "$u" >/dev/null 2>&1 || useradd --system --no-create-home --shell /usr/sbin/nologin "$u"
    install -d -o "$u" -g "$u" -m 750 "/var/lib/$u"
done
[ -e devmgr/data ] || ln -s /var/lib/devmgr devmgr/data
install -m 644 deploy/devmgr.service deploy/mqttviz.service /etc/systemd/system/
install -m 644 deploy/nginx-oheztouch.conf /etc/nginx/sites-available/oheztouch
ln -sf ../sites-available/oheztouch /etc/nginx/sites-enabled/oheztouch
nginx -t
systemctl daemon-reload
systemctl enable --now devmgr.service mqttviz.service
systemctl reload nginx
