# SPDX-License-Identifier: MIT
import os,sys,gi,zipfile
from urllib.parse import urlparse, unquote
from pathlib import Path
gi.require_version('Gtk','3.0')
from gi.repository import Gtk,Gdk
mode=sys.argv[1]
w=Gtk.Window(title='DnD '+mode)
w.set_default_size(300,200)
label=Gtk.EventBox()
label.add(Gtk.Label(label=mode))
w.add(label)
targets=[Gtk.TargetEntry.new('text/uri-list',0,0)]
if mode=='source':
    label.drag_source_set(Gdk.ModifierType.BUTTON1_MASK,targets,Gdk.DragAction.COPY)
    archive = Path(os.environ['DND_QA'])/'sample.zip'
    with zipfile.ZipFile(archive, 'w') as output:
        output.writestr('test.txt', 'opossumWM drag and drop')
    label.connect('drag-data-get',lambda widget,ctx,data,info,time:data.set_uris([archive.as_uri()]))
else:
    label.drag_dest_set(Gtk.DestDefaults.ALL,targets,Gdk.DragAction.COPY)
    def receive(widget,ctx,x,y,data,info,time):
        with zipfile.ZipFile(unquote(urlparse(data.get_uris()[0]).path)) as archive:
            assert archive.read('test.txt') == b'opossumWM drag and drop'
        Path(os.environ['DND_QA']+'/received').write_text('\n'.join(data.get_uris()))
        ctx.finish(True,False,time)
    label.connect('drag-data-received',receive)
w.show_all()
Gtk.main()
