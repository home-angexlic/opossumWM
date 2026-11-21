#!/usr/bin/env python3
"""Open an output through the desktop portal and verify changing PipeWire frames."""
import os
import subprocess
import sys
from pathlib import Path

from gi.repository import Gio, GLib

SERVICE = "org.freedesktop.portal.Desktop"
DESKTOP = "/org/freedesktop/portal/desktop"
SCREENCAST = "org.freedesktop.portal.ScreenCast"
REQUEST = "org.freedesktop.portal.Request"

bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
unique = bus.get_unique_name()[1:].replace(".", "_")


def options(**values):
    return {key: GLib.Variant(signature, value) for key, (signature, value) in values.items()}


def request(method, signature, *args, **settings):
    token = "smoke_" + method.lower()
    path = f"{DESKTOP}/request/{unique}/{token}"
    result = []
    loop = GLib.MainLoop()

    def response(connection, sender, object_path, interface, signal, params, user_data):
        result.append(params.unpack())
        loop.quit()

    def timeout():
        loop.quit()
        return GLib.SOURCE_REMOVE

    subscription = bus.signal_subscribe(SERVICE, REQUEST, "Response", path, None,
                                        Gio.DBusSignalFlags.NONE, response, None)
    timer = GLib.timeout_add_seconds(12, timeout)
    try:
        params = GLib.Variant(signature, (*args, options(handle_token=("s", token), **settings)))
        reply = bus.call_sync(SERVICE, DESKTOP, SCREENCAST, method, params, GLib.VariantType.new("(o)"),
                              Gio.DBusCallFlags.NONE, 10000, None)
        if reply.unpack() != (path,):
            raise RuntimeError(f"{method} returned a different request path: {reply.unpack()}")
        loop.run()
        if not result or result[0][0] != 0:
            raise RuntimeError(f"{method} did not succeed: {result}")
        return result[0][1]
    finally:
        source = loop.get_context().find_source_by_id(timer)
        if source is not None:
            source.destroy()
        bus.signal_unsubscribe(subscription)


session = request("CreateSession", "(a{sv})", session_handle_token=("s", "opossum_smoke"))["session_handle"]
try:
    request("SelectSources", "(oa{sv})", session, types=("u", 1), cursor_mode=("u", 1))
    streams = request("Start", "(osa{sv})", session, "")["streams"]
    assert len(streams) == 1, streams
    node, properties = streams[0]
    serial = properties.get("pipewire-serial")
    source = f"target-object={serial}" if serial is not None else f"path={node}"
    response, fds = bus.call_with_unix_fd_list_sync(
        SERVICE, DESKTOP, SCREENCAST, "OpenPipeWireRemote", GLib.Variant("(oa{sv})", (session, {})),
        GLib.VariantType.new("(h)"), Gio.DBusCallFlags.NONE, 10000, None, None)
    fd = fds.get(response.unpack()[0])
    try:
        target = Path(sys.argv[1])
        frames = 30
        # Release PipeWire's shared buffers as soon as the test consumer copies them.
        subprocess.run(["gst-launch-1.0", "-q", "pipewiresrc", f"fd={fd}", source,
                        f"num-buffers={frames}", "always-copy=true", "!", "video/x-raw",
                        "!", "filesink", "enable-last-sample=false", f"location={target}"],
                       pass_fds=(fd,), check=True, timeout=30)
        frame_size, remainder = divmod(target.stat().st_size, frames)
        assert frame_size and not remainder, "Incomplete PipeWire video frames"
        with target.open("rb") as stream:
            first = stream.read(frame_size)
            assert any(stream.read(frame_size) != first for _ in range(frames - 1)), "Static PipeWire stream"
        print(f"PASS: Desktop portal delivered {frames} PipeWire frames with changing screen content")
    finally:
        os.close(fd)
finally:
    bus.call_sync(SERVICE, session, "org.freedesktop.portal.Session", "Close", None, None,
                  Gio.DBusCallFlags.NONE, 10000, None)
