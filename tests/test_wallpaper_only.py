#!/usr/bin/env python3
"""Verify wallpapers cannot run old palette hooks or overwrite theme settings."""
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile

HELPER = Path(__file__).resolve().parents[1] / 'tools' / 'opossumwm-wallpaper'

with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    commands = root / 'bin'
    commands.mkdir()
    log = root / 'mock.log'
    config = root / '.config/opossumwm/config.toml'
    config.parent.mkdir(parents=True)
    original = '[theme]\nbackground = "#101014"\n[decoration]\nactive_border = "#7AA2FF"\n'
    config.write_text(original)
    image = root / 'wallpaper.png'
    image.write_bytes(b'wallpaper-test')
    for command in ('wal', 'opossumwm-pywal', 'possumwall-colors'):
        path = commands / command
        path.write_text('#!/bin/sh\nprintf "%s\\n" "' + command + '" >> "$MOCK_LOG"\n')
        path.chmod(0o755)
    swaybg = commands / 'swaybg'
    swaybg.write_text('#!/bin/sh\nprintf "swaybg %s\\n" "$*" >> "$MOCK_LOG"\nexec sleep 30\n')
    swaybg.chmod(0o755)
    environment = {
        **os.environ,
        'PATH': str(commands) + os.pathsep + os.environ.get('PATH', ''),
        'WAYLAND_DISPLAY': 'wayland-wallpaper-test',
        'XDG_RUNTIME_DIR': directory,
        'HOME': directory,
        'MOCK_LOG': str(log),
    }
    pidfile = root / 'opossumwm-swaybg-wayland-wallpaper-test.pid'
    try:
        result = subprocess.run([sys.executable, str(HELPER), str(image)],
                                env=environment, capture_output=True, text=True, timeout=10)
        assert result.returncode == 0, (result.stdout, result.stderr)
        assert 'Wallpaper updated:' in result.stdout, result.stdout
        assert log.read_text().splitlines() == ['swaybg -i ' + str(image) + ' -m fill']
        assert config.read_text() == original
        assert not (root / '.cache/wal').exists()
    finally:
        if pidfile.exists():
            os.kill(int(pidfile.read_text()), signal.SIGTERM)
print('Wallpaper applied without invoking any palette helpers or changing theme configs')
