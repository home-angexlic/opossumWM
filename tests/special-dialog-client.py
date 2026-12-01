# SPDX-License-Identifier: MIT
import sys,gi
gi.require_version('Gtk','3.0')
from gi.repository import Gtk,Gdk,GLib
steam = sys.argv[1] == 'steam'
name = 'steam' if steam else 'polkit-gnome-authentication-agent-1'
GLib.set_prgname(name)
Gdk.set_program_class(name)
w=Gtk.Window(title='Steam Client Updater' if steam else 'Authentication required')
w.set_default_size(400,200)
w.set_resizable(False)
w.set_type_hint(Gdk.WindowTypeHint.NORMAL)
w.add(Gtk.Label(label='Standalone helper window'))
w.show_all()
GLib.timeout_add(1000,lambda:Gtk.main_quit() or False)
Gtk.main()
