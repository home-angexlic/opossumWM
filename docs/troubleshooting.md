# Session and app troubleshooting

Run `opossumwm --doctor` inside the session. It checks the current config, XWayland and `DISPLAY`, the portal and PipeWire, the authentication agent, and optional NetworkManager and Secret Service connections. A missing optional service matters only when the app you use needs it.

For an app whose popup tiles, opens behind its parent, or takes the screen, start a direct session from a TTY with:

```sh
opossumwm-session --verbose 2> ~/opossumwm.log
```

Open the affected app and popup, then inspect `Window role` and `Window layout` lines in the log. They show the app ID, title, whether opossumWM classified it as a dialog, and the final floating or tiled layout. Report those lines with the app name and what you expected. Native menus inside an app are drawn by that app and have no separate compositor window.

For damaged updates, run `./update.sh` from the repository root. It checks the Git checkout, makes a fresh clone beside a corrupt one, and uses the verified installer if pacman ownership needs repair. Your personal config is preserved. The normal `git pull --ff-only` and `makepkg -si` workflow still works for healthy installations.
