# SPDX-License-Identifier: MIT
import gi,sys
gi.require_version('Gtk','4.0')
from gi.repository import Gtk,GLib
app=Gtk.Application(application_id='org.opossum.RoleProbe')
windows=[]
def activate(app):
 w=Gtk.ApplicationWindow(application=app,title='Normal file manager');w.set_default_size(600,400);w.set_child(Gtk.Label(label='Normal main window'));w.present();windows.append(w)
 def modal():
  d=Gtk.Window(title='Settings dialog',transient_for=w,modal=True);d.set_default_size(300,200);d.set_child(Gtk.Label(label='Modal settings'));d.present();windows.append(d);return False
 GLib.timeout_add(1000,modal)
 GLib.timeout_add(2600,lambda:app.quit() or False)
app.connect('activate',activate);app.run([])
