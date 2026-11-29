# Deployment of devmgr and mqttviz on a Debian host

Both tools need only Python 3 (tested with 3.13) and nginx.
They run read-only (`--read-only`): no firmware update, no config save,
no restart, no chime, no MQTT publish.

    /opt/oheztouch/{devmgr,mqttviz,deploy}    code, owned by root
    /var/lib/devmgr, /var/lib/mqttviz         state, owned by the service user
    http://<host>:8088/                       devmgr (nginx -> 127.0.0.1:18088)
    http://<host>:8089/                       mqttviz (nginx -> 127.0.0.1:18089)

Copy devmgr, mqttviz, deploy and main/version.h (devmgr reads the expected
version from it) to /opt/oheztouch and run `deploy/install.sh`
as root. The fleet log stays off (no broker set in devmgr): the panels
would be probed once per minute by a second recorder.
