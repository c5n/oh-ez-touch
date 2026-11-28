#!/usr/bin/env python3
"""Announce a release to the panels over MQTT, for the Home Assistant
firmware update entity.

Per OTA image of a release directory, publishes one retained message:

    <base topic>/release/<target name>/latest

    {"version": "0.97", "git": "<commit>", "target": "ArduiTouch-HA",
     "url": "<url base>/oh-ez-touch-0.97-arduitouch_ha.bin",
     "sha256": "<64 hex digits>", "size": 1234567}

<target name> is the name the firmware reports (TARGETS in batchupdate.py):
a panel listens to its own target's topic only. A panel with "Publish
discovery and updates" on offers the release in Home Assistant when it is
newer than what it runs, and downloads it from the URL when somebody presses
Install. See doc/update.md.

The release directory must be served over plain HTTP under --url-base, for
example:

    python3 -m http.server -d release/0.97 8000

Usage:

    tools/release_announce.py --broker mqtt.local --url-base http://host:8000
    tools/release_announce.py --broker mqtt.local:1884 --url-base URL --release 0.97
    tools/release_announce.py --broker mqtt.local --withdraw     # clear 'latest'

    # one image that is not in a release directory (a test build):
    tools/release_announce.py --broker mqtt.local --image build/x/oh-ez-touch.bin \\
        --target-name ArduiTouch-HA --version 0.96 --git <commit> \\
        --url http://host:8000/oh-ez-touch.bin

Needs nothing but Python 3: the MQTT client below speaks just enough MQTT
3.1.1 to publish a retained message at QoS 1.
"""

import argparse
import hashlib
import json
import os
import socket
import struct
import sys
from pathlib import Path

# tools/ is sys.path[0] when this runs as a script.
from batchupdate import REPO_ROOT, TARGETS, latest_release

DEFAULT_TOPIC = "oheztouch"

# The file build_release.py writes with the commit the release was built from.
GIT_FILE = "GIT"

# The limits the firmware applies (mqtt/ha_discovery.hpp, ohez_mqtt.hpp): a
# message past them is dropped by the panel with a log line only.
URL_MAX = 191
MESSAGE_MAX = 511


# --------------------------------------------------------------------- MQTT

def _mqtt_string(text):
    data = text.encode("utf-8")
    return struct.pack("!H", len(data)) + data


def _mqtt_packet(kind, body):
    """A fixed header with the remaining length, then the body."""
    length = len(body)
    encoded = bytearray()
    while True:
        byte = length % 128
        length //= 128
        if length:
            byte |= 0x80
        encoded.append(byte)
        if not length:
            break
    return bytes([kind]) + bytes(encoded) + body


def _recv_packet(sock):
    """One packet: (type byte, body)."""
    head = sock.recv(1)
    if not head:
        raise ConnectionError("broker closed the connection")
    length = 0
    shift = 0
    while True:
        byte = sock.recv(1)
        if not byte:
            raise ConnectionError("broker closed the connection")
        length |= (byte[0] & 0x7F) << shift
        shift += 7
        if not byte[0] & 0x80:
            break
    body = b""
    while len(body) < length:
        chunk = sock.recv(length - len(body))
        if not chunk:
            raise ConnectionError("broker closed the connection")
        body += chunk
    return head[0], body


class MqttPublisher:
    """CONNECT, PUBLISH retained at QoS 1 (waiting for each PUBACK),
    DISCONNECT. Nothing else."""

    def __init__(self, host, port, user=None, password=None, timeout=10):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.packet_id = 0
        flags = 0x02  # clean session
        payload = _mqtt_string("ohez-release-%d" % os.getpid())
        if user:
            flags |= 0x80
            payload += _mqtt_string(user)
            if password:
                flags |= 0x40
                payload += _mqtt_string(password)
        body = _mqtt_string("MQTT") + bytes([4, flags]) + struct.pack("!H", 30) + payload
        self.sock.sendall(_mqtt_packet(0x10, body))
        kind, ack = _recv_packet(self.sock)
        if kind != 0x20 or len(ack) < 2 or ack[1] != 0:
            raise ConnectionError("broker refused the connection (CONNACK %s)" % ack.hex())

    def publish(self, topic, payload, retain=True):
        self.packet_id = self.packet_id % 65535 + 1
        body = _mqtt_string(topic) + struct.pack("!H", self.packet_id) + payload
        kind = 0x30 | 0x02 | (0x01 if retain else 0)  # QoS 1
        self.sock.sendall(_mqtt_packet(kind, body))
        while True:
            kind, ack = _recv_packet(self.sock)
            if kind & 0xF0 == 0x40 and struct.unpack("!H", ack[:2])[0] == self.packet_id:
                return

    def close(self):
        try:
            self.sock.sendall(_mqtt_packet(0xE0, b""))
        finally:
            self.sock.close()


def parse_broker(text):
    """host or host:port, port 1883 by default."""
    if ":" in text:
        host, port = text.rsplit(":", 1)
        return host, int(port)
    return text, 1883


# ------------------------------------------------------------- announcements

def release_topic(base, target_name):
    return "%s/release/%s/latest" % (base.strip("/") or DEFAULT_TOPIC, target_name)


def check_url(url):
    """Refuse a URL the panel would refuse: plain HTTP, printable ASCII
    without blanks, at most URL_MAX characters."""
    if not url.startswith("http://"):
        raise SystemExit("error: %s: the panels fetch over plain http:// only" % url)
    if len(url) > URL_MAX:
        raise SystemExit("error: %s: longer than %d characters" % (url, URL_MAX))
    if any(ord(c) <= 0x20 or ord(c) >= 0x7f for c in url):
        raise SystemExit("error: %r: blanks or non-ASCII characters" % url)


def encode(message):
    """The message as the panel receives it, refused when too long."""
    payload = json.dumps(message, separators=(",", ":")).encode()
    if len(payload) > MESSAGE_MAX:
        raise SystemExit("error: the announcement is %d bytes, the panels take %d"
                         % (len(payload), MESSAGE_MAX))
    return payload


def announcement(image, version, target_name, url, git=None):
    """The JSON a panel reads, for one image file."""
    check_url(url)
    data = Path(image).read_bytes()
    message = {
        "version": version,
        "target": target_name,
        "url": url,
        "sha256": hashlib.sha256(data).hexdigest(),
        "size": len(data),
    }
    if git:
        message["git"] = git
    return message


def release_images(outdir, version):
    """(target, target name, path) of every OTA image of a release
    directory whose target the firmware can name. The recovery image is
    left out: it has no MQTT client to be told about it."""
    found = []
    prefix = "oh-ez-touch-%s-" % version
    for path in sorted(Path(outdir).glob(prefix + "*.bin")):
        target = path.name[len(prefix):-len(".bin")]
        if target in TARGETS:
            found.append((target, TARGETS[target], path))
    return found


def announce_release(outdir, version, url_base, broker, base_topic=DEFAULT_TOPIC,
                     targets=None, user=None, password=None, log=print):
    """Publish 'latest' for every image of a release directory. Returns the
    number of messages published."""
    outdir = Path(outdir)
    git_file = outdir / GIT_FILE
    git = git_file.read_text().strip() if git_file.is_file() else None
    if git is None:
        log("note: %s has no %s file; the panels compare the version number only"
            % (outdir, GIT_FILE))

    images = [entry for entry in release_images(outdir, version)
              if targets is None or entry[0] in targets]
    if not images:
        raise SystemExit("no OTA images of %s in %s" % (version, outdir))

    host, port = parse_broker(broker)
    client = MqttPublisher(host, port, user, password)
    try:
        for target, name, path in images:
            url = "%s/%s" % (url_base.rstrip("/"), path.name)
            message = announcement(path, version, name, url, git)
            topic = release_topic(base_topic, name)
            client.publish(topic, encode(message))
            log("%-16s %s -> %s" % (target, topic, url))
    finally:
        client.close()
    return len(images)


def withdraw(broker, base_topic=DEFAULT_TOPIC, names=None, user=None, password=None,
             log=print):
    """Clear the retained 'latest' of every target (or of the given names)."""
    host, port = parse_broker(broker)
    client = MqttPublisher(host, port, user, password)
    try:
        for name in names or sorted(set(TARGETS.values())):
            topic = release_topic(base_topic, name)
            client.publish(topic, b"")
            log("cleared %s" % topic)
    finally:
        client.close()


def main():
    parser = argparse.ArgumentParser(
        description="Publish a release's 'latest' announcement for the Home "
                    "Assistant update entity of the panels.")
    parser.add_argument("--broker", required=True, metavar="HOST[:PORT]",
                        help="the MQTT broker the panels use")
    parser.add_argument("--user", help="broker user name")
    parser.add_argument("--password",
                        help="broker password (better: the environment variable "
                             "OHEZ_MQTT_PASSWORD, which ps does not show)")
    parser.add_argument("--topic", default=DEFAULT_TOPIC,
                        help="the panels' base topic (default %(default)s)")
    parser.add_argument("--url-base", metavar="URL",
                        help="where the release directory is served, e.g. "
                             "http://host:8000")
    parser.add_argument("--release", metavar="X.Y",
                        help="the release under release/ (default: the latest)")
    parser.add_argument("-t", "--targets", nargs="+", choices=sorted(TARGETS),
                        metavar="TARGET", help="announce only these targets")
    parser.add_argument("--withdraw", action="store_true",
                        help="clear the announcement instead")
    single = parser.add_argument_group("a single image")
    single.add_argument("--image", help="an image file outside a release directory")
    single.add_argument("--target-name",
                        help="the target the firmware reports, e.g. ArduiTouch-HA")
    single.add_argument("--version", help="the image's version, e.g. 0.96")
    single.add_argument("--git", help="the commit the image was built from")
    single.add_argument("--url", help="where the image is served")
    args = parser.parse_args()
    if args.password is None:
        args.password = os.environ.get("OHEZ_MQTT_PASSWORD")

    if args.withdraw:
        names = [args.target_name] if args.target_name else (
            [TARGETS[t] for t in args.targets] if args.targets else None)
        withdraw(args.broker, args.topic, names, args.user, args.password)
        return 0

    if args.image:
        for option in ("target_name", "version", "url"):
            if getattr(args, option) is None:
                parser.error("--image needs --%s" % option.replace("_", "-"))
        message = announcement(args.image, args.version, args.target_name, args.url, args.git)
        host, port = parse_broker(args.broker)
        client = MqttPublisher(host, port, args.user, args.password)
        try:
            topic = release_topic(args.topic, args.target_name)
            client.publish(topic, encode(message))
        finally:
            client.close()
        print("%s -> %s" % (topic, args.url))
        return 0

    if not args.url_base:
        parser.error("--url-base is required to announce a release")
    version = args.release or latest_release()
    if version is None:
        parser.error("no release under release/; build one with build_release.py")
    outdir = Path(REPO_ROOT) / "release" / version
    if not outdir.is_dir():
        parser.error("release %s not found under release/" % version)
    announce_release(outdir, version, args.url_base, args.broker, args.topic,
                     args.targets, args.user, args.password)
    return 0


if __name__ == "__main__":
    sys.exit(main())
