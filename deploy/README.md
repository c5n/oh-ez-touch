# Deployment of devmgr and mqttviz on a Debian host

Both tools need only Python 3 (tested with 3.13) and nginx.
mqttviz runs read-only (`--read-only`, no MQTT publish). devmgr can change
panels, but nginx asks for HTTP Basic Auth on every non-GET request
(`/etc/nginx/devmgr.htpasswd`, created on the host, never in git).

    /opt/oheztouch/{devmgr,mqttviz,deploy}    code, owned by root
    /var/lib/devmgr, /var/lib/mqttviz         state, owned by the service user
    http://<host>:8088/                       devmgr (nginx -> 127.0.0.1:18088)
    http://<host>:8089/                       mqttviz (nginx -> 127.0.0.1:18089)

Copy devmgr, mqttviz, deploy and main/version.h (devmgr reads the expected
version from it) to /opt/oheztouch and run `deploy/install.sh`
as root. The fleet log of devmgr is set in its settings page (broker host, prefix,
probe interval). Run only one recorder per fleet: each one probes every
panel once per interval.
