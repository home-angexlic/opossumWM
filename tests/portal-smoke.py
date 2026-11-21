#!/usr/bin/env python3
"""Open a monitor or window through the portal and verify changing PipeWire frames."""
import os
import subprocess
import sys
from pathlib import Path

from gi.repository import Gio, GLib

SERVICE = "org.freedesktop.portal.Desktop"
DESKTOP = "/org/freedesktop/portal/desktop"
SCREENCAST = "org.freedesktop.portal.ScreenCast"
REQUEST = "org.freedesktop.portal.Request"
SESSION = "org.freedesktop.portal.Session"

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


consumer, kind, *ready_path = sys.argv[1:]
source_type = {"monitor": 1, "window": 2}[kind]
session = request("CreateSession", "(a{sv})", session_handle_token=("s", "opossum_smoke"))["session_handle"]
closed = False
close_loop = GLib.MainLoop()


def session_closed(*_):
    global closed
    closed = True
    close_loop.quit()


def close_timeout():
    close_loop.quit()
    return GLib.SOURCE_REMOVE


subscription = bus.signal_subscribe(SERVICE, SESSION, "Closed", session, None,
                                    Gio.DBusSignalFlags.NONE, session_closed)
try:
    request("SelectSources", "(oa{sv})", session, types=("u", source_type), cursor_mode=("u", 1))
    streams = request("Start", "(osa{sv})", session, "")["streams"]
    assert len(streams) == 1, streams
    node, properties = streams[0]
    assert properties.get("source_type", source_type) == source_type, properties
    serial = properties.get("pipewire-serial")
    response, fds = bus.call_with_unix_fd_list_sync(
        SERVICE, DESKTOP, SCREENCAST, "OpenPipeWireRemote", GLib.Variant("(oa{sv})", (session, {})),
        GLib.VariantType.new("(h)"), Gio.DBusCallFlags.NONE, 10000, None, None)
    fd = fds.get(response.unpack()[0])
    try:
        subprocess.run([consumer, str(fd), str(node), str(serial) if serial is not None else "", kind],
                       pass_fds=(fd,), check=True, timeout=25)
    finally:
        os.close(fd)
    if ready_path:
        Path(ready_path[0]).touch()
        timer = GLib.timeout_add_seconds(10, close_timeout)
        close_loop.run()
        if closed:
            GLib.source_remove(timer)
        assert closed, "Portal did not end the selected window's stream"
        print("PASS: the compositor ended the window's portal session")
finally:
    bus.signal_unsubscribe(subscription)
    if not closed:
        bus.call_sync(SERVICE, session, SESSION, "Close", None, None, Gio.DBusCallFlags.NONE, 10000, None)
