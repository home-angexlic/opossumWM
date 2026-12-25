/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wlr/config.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/util/log.h>
#include "desktop.h"
#include "server.h"

static bool executable(const char *path) {
	struct stat info;
	return stat(path, &info) == 0 && S_ISREG(info.st_mode) && access(path, X_OK) == 0;
}

static bool command_available(const char *command) {
	if (strchr(command, '/') != NULL) {
		return executable(command);
	}
	const char *path = getenv("PATH");
	if (path == NULL) {
		path = "/usr/bin:/bin";
	}
	for (const char *dir = path; ; ) {
		size_t length = strcspn(dir, ":");
		char candidate[PATH_MAX];
		if (length < sizeof(candidate)) {
			int written = snprintf(candidate, sizeof(candidate), "%.*s/%s",
				length == 0 ? 1 : (int)length, length == 0 ? "." : dir, command);
			if (written >= 0 && (size_t)written < sizeof(candidate) && executable(candidate)) {
				return true;
			}
		}
		if (dir[length] == '\0') {
			return false;
		}
		dir += length + 1;
	}
}

static bool start_client(char *const argv[], bool replace) {
	if (!replace) {
		return server_spawn(argv);
	}
	execvp(argv[0], argv);
	wlr_log_errno(WLR_ERROR, "Could not start %s", argv[0]);
	return false;
}

static char *terminal_command(void) {
	char *name = getenv("OPOSSUMWM_TERMINAL");
	return name != NULL && *name != '\0' ? name : "foot";
}

static bool desktop_command(const struct config *config, bool launcher, bool replace) {
	struct config loaded;
	bool owned = config == NULL;
	if (owned) {
		char *path = config_user_path("opossumwm/config.toml");
		bool ok = config_load(&loaded, path, true);
		free(path);
		if (!ok) { return false; }
		config = &loaded;
	}
	const char *command = launcher ? config->desktop.launcher : config->desktop.terminal;
	if (!launcher && getenv("OPOSSUMWM_TERMINAL") != NULL && *getenv("OPOSSUMWM_TERMINAL") != '\0') { command = terminal_command(); }
	if (command == NULL) { command = launcher ? "rofi -show drun" : terminal_command(); }
	bool ok = true;
	if (*command != '\0') {
		char *const argv[] = {"/bin/sh", "-c", (char *)command, NULL};
		ok = start_client(argv, replace);
	}
	if (owned) { config_finish(&loaded); }
	return ok;
}

bool desktop_terminal(const struct config *config, bool replace) { return desktop_command(config, false, replace); }
bool desktop_launcher(const struct config *config, bool replace) { return desktop_command(config, true, replace); }

bool desktop_has_xwayland(void) {
#ifdef WLR_HAS_XWAYLAND
	return command_available("Xwayland");
#else
	return false;
#endif
}

bool desktop_on_vt(void) {
	for (int fd = STDIN_FILENO; fd <= STDERR_FILENO; ++fd) {
		const char *name = ttyname(fd);
		if (name != NULL && strncmp(name, "/dev/tty", 8) == 0 &&
				strspn(name + 8, "0123456789") == strlen(name + 8) && name[8] != '\0') {
			return true;
		}
	}
	return false;
}

bool desktop_start(const struct config *config, bool nested) {
	const char *names[] = {"OPOSSUMWM_DESKTOP_BAR", "OPOSSUMWM_DESKTOP_NOTIFICATIONS", "OPOSSUMWM_DESKTOP_STARTUP"};
	const char *values[] = {config->desktop.bar, config->desktop.notifications, config->desktop.startup};
	for (size_t i = 0; i < 3; ++i) {
		if (values[i] != NULL) { setenv(names[i], values[i], 1); } else { unsetenv(names[i]); }
	}
	char *const argv[] = {OPOSSUMWM_DESKTOP_DIR "/autostart", nested ? "--nested" : "--direct", NULL};
	if (!executable(argv[0])) {
		wlr_log(WLR_ERROR, "Desktop startup files are missing. Install opossumWM or use --startup for a custom session.");
		return false;
	}
	const char *persist = getenv("OPOSSUMWM_CLIPBOARD_PERSIST");
	if ((persist == NULL || strcmp(persist, "0") != 0) && command_available("wl-clip-persist")) {
		char *const clipboard[] = {"wl-clip-persist", "--clipboard", "both", "--selection-size-limit", "16777216", NULL};
		start_client(clipboard, false);
	}
	return server_spawn(argv);
}

static bool runtime_has(const char *name) {
	const char *runtime = getenv("XDG_RUNTIME_DIR");
	if (runtime == NULL || runtime[0] != '/') {
		return false;
	}
	char path[PATH_MAX];
	int size = snprintf(path, sizeof(path), "%s/%s", runtime, name);
	struct stat info;
	return size >= 0 && (size_t)size < sizeof(path) && stat(path, &info) == 0 &&
		(*name == '\0' ? S_ISDIR(info.st_mode) && info.st_uid == geteuid() &&
			(info.st_mode & 0777) == 0700 && access(path, W_OK | X_OK) == 0 : S_ISSOCK(info.st_mode));
}

/* Read the output from a fixed local diagnostic command. */
static bool command_line(const char *command, char *line, size_t size) {
	FILE *stream = popen(command, "r");
	if (stream == NULL) {
		return false;
	}
	bool read = fgets(line, (int)size, stream) != NULL;
	return pclose(stream) == 0 && read;
}

static void doctor_screencast(void) {
	const char *desktop = getenv("XDG_CURRENT_DESKTOP"), *display = getenv("WAYLAND_DISPLAY");
	if (desktop == NULL || strcmp(desktop, "opossumwm") != 0 ||
			display == NULL || *display == '\0' || !command_available("busctl")) {
		return;
	}
	char property[48];
	unsigned int types;
	if (!command_line("busctl --user --timeout=4s get-property "
			"org.freedesktop.portal.Desktop /org/freedesktop/portal/desktop "
			"org.freedesktop.portal.ScreenCast AvailableSourceTypes 2>/dev/null",
			property, sizeof(property)) || sscanf(property, "u %u", &types) != 1 || (types & 3) == 0) {
		puts("[fix] Apps cannot see a ScreenCast portal with available sources.");
		puts("[hint] Check portal routing and journalctl --user -b -u xdg-desktop-portal -u xdg-desktop-portal-wlr.");
		return;
	}
	printf("[ok] ScreenCast advertises %s.\n", (types & 3) == 3 ? "monitors and windows" :
		(types & 1) != 0 ? "monitors" : "windows");
}

static void doctor_portal(void) {
	if (!executable(OPOSSUMWM_LIBEXECDIR "/xdg-desktop-portal")) {
		puts("[optional] Portal is missing. Install xdg-desktop-portal and xdg-desktop-portal-gtk for desktop dialogs.");
	} else {
		puts("[ok] Desktop portal is installed.");
	}
	if (!command_available("pipewire") || !command_available("wireplumber")) {
		puts("[optional] Install pipewire and wireplumber for screen sharing.");
	} else if (!runtime_has("pipewire-0")) {
		puts("[hint] PipeWire's default socket is absent. Check pipewire.socket and wireplumber.service in your user session.");
	} else {
		puts("[ok] PipeWire's default socket is available.");
	}
	if (!executable(OPOSSUMWM_LIBEXECDIR "/xdg-desktop-portal-wlr")) {
		puts("[optional] Install xdg-desktop-portal-wlr 0.9.0 or later for monitor and window sharing.");
		return;
	}
	char version[96], release[64];
	if ((command_line("pacman -Q xdg-desktop-portal-wlr 2>/dev/null", version, sizeof(version)) ||
			command_line("dpkg-query -W -f='${Version}' xdg-desktop-portal-wlr 2>/dev/null", version, sizeof(version))) &&
			sscanf(version, "%63s", release) == 1) {
		if (strchr(version, ' ') != NULL) {
			sscanf(version, "%*s %63s", release);
		}
		int major, minor;
		const char *numbers = strchr(release, ':');
		numbers = numbers == NULL ? release : numbers + 1;
		if (sscanf(numbers, "%d.%d", &major, &minor) == 2 && major == 0 && minor < 9) {
			printf("[hint] xdg-desktop-portal-wlr %s needs an upgrade for window sharing (0.9.0 or later).\n", release);
			return;
		}
		printf("[ok] xdg-desktop-portal-wlr %s is installed.\n", release);
	} else {
		puts("[info] Found the wlr portal. Window sharing requires version 0.9.0 or later.");
	}
	doctor_screencast();
}

bool desktop_doctor(const char *config_path, const struct config *config) {
	bool ready = config != NULL;
	printf("opossumWM %s desktop checks\n", OPOSSUMWM_VERSION);
	if (config != NULL) {
		printf("[ok] Configuration is valid%s%s.\n", config_path != NULL ? " for " : "",
			config_path != NULL ? config_path : "");
	} else {
		puts("[fix] Configuration is invalid. Correct the settings reported above and rerun --check-config.");
	}
	if (runtime_has("")) {
		puts("[ok] XDG_RUNTIME_DIR is usable.");
	} else {
		puts("[fix] XDG_RUNTIME_DIR is missing or unusable. Log into a normal local user session.");
		ready = false;
	}
	const char *display = getenv("WAYLAND_DISPLAY");
	if ((display != NULL && *display != '\0') || getenv("WAYLAND_SOCKET") != NULL) {
		puts("[info] Run opossumwm --nested --desktop for a desktop inside this Wayland session.");
	} else if (desktop_on_vt()) {
		puts("[info] Run opossumwm to start the desktop from this Linux console.");
	}

	const struct binding *terminal = config != NULL ?
		config_binding(config, false, WLR_MODIFIER_LOGO, XKB_KEY_Return) : NULL;
	const struct binding *launcher = config != NULL ?
		config_binding(config, false, WLR_MODIFIER_LOGO, XKB_KEY_d) : NULL;
	if (terminal != NULL && terminal->action != BIND_TERMINAL) {
		puts("[info] Super+Enter has a custom binding.");
	} else if (command_available(terminal_command())) {
		printf("[ok] Terminal %s is available.\n", terminal_command());
	} else {
		printf("[fix] Terminal %s is missing. Install foot or correct OPOSSUMWM_TERMINAL.\n", terminal_command());
		ready = false;
	}

	char font[256];
	int spacing;
	bool monospace = command_line("fc-match -f '%{spacing} %{family}\n' monospace 2>/dev/null", font, sizeof(font)) &&
		sscanf(font, "%d", &spacing) == 1 && spacing >= 100;
	if (monospace) {
		char *family = strchr(font, ' ');
		if (family != NULL) {
			family[strcspn(family, "\n")] = '\0';
		}
		printf("[ok] Monospace font%s is available.\n", family != NULL ? family : "");
	} else if (strcmp(terminal_command(), "foot") == 0) {
		puts("[fix] Foot needs a monospace font. Install ttf-dejavu (Arch) or fonts-dejavu-core (Debian).");
		ready = false;
	} else {
		puts("[hint] No monospace font was found. Install ttf-dejavu for terminal applications.");
	}

	if (launcher != NULL && launcher->action != BIND_LAUNCHER) {
		puts("[info] Super+D has a custom binding.");
	} else if (command_available("rofi")) {
		puts("[ok] Rofi is available.");
	} else {
		puts("[fix] The launcher is missing. Install rofi with your package manager.");
		ready = false;
	}
	if (!command_available("waybar")) {
		puts("[optional] Install waybar for the desktop panel.");
	}
	if (!desktop_has_xwayland()) {
		puts("[fix] Install xorg-xwayland (Arch) or xwayland (Debian) for X11 applications such as Steam.");
		ready = false;
	} else if (getenv("XDG_CURRENT_DESKTOP") != NULL &&
			strcmp(getenv("XDG_CURRENT_DESKTOP"), "opossumwm") == 0) {
		const char *xdisplay = getenv("DISPLAY");
		puts(xdisplay != NULL && *xdisplay != '\0' ?
			"[ok] DISPLAY is set for X11 applications." :
			"[fix] DISPLAY is unset; restart the opossumWM session before launching Steam.");
	}
	const char *agent = getenv("OPOSSUMWM_POLKIT_AGENT");
	if (agent != NULL && strcmp(agent, "none") == 0) {
		puts("[info] The session PolicyKit agent is disabled by OPOSSUMWM_POLKIT_AGENT.");
	} else if (executable(agent != NULL ? agent :
			"/usr/lib/polkit-gnome/polkit-gnome-authentication-agent-1") ||
			(agent == NULL && command_available("lxpolkit"))) {
		puts("[ok] A PolicyKit authentication agent is available for direct desktop sessions.");
	} else {
		puts("[fix] Install polkit-gnome (Arch), lxpolkit (Debian), or set OPOSSUMWM_POLKIT_AGENT to an executable path.");
		ready = false;
	}
	if (command_available("busctl")) {
		char owner[96];
		if (command_line("busctl --system --timeout=2s get-name-owner org.freedesktop.PolicyKit1 2>/dev/null", owner, sizeof(owner))) {
			puts("[ok] PolicyKit system service is available for authentication requests.");
		} else {
			puts("[fix] PolicyKit system service is unavailable. Check polkit.service and your system D-Bus session.");
			ready = false;
		}
	}
	if (command_available("busctl") && runtime_has("bus")) {
		char line[96];
		if (command_line("busctl --user --timeout=2s get-name-owner org.freedesktop.secrets 2>/dev/null", line, sizeof(line)))
			puts("[ok] Secret Service is available for application credentials.");
		else
			puts("[optional] No Secret Service is running. Install and start gnome-keyring if a VPN app cannot save credentials.");
		if (command_line("busctl --system --timeout=2s get-name-owner org.freedesktop.NetworkManager 2>/dev/null", line, sizeof(line)))
			puts("[ok] NetworkManager is running for VPN connections.");
		else
			puts("[optional] NetworkManager is unavailable. Run sudo systemctl enable --now NetworkManager if your VPN uses it.");
	}
	if (command_available("wl-clip-persist")) {
		puts("[ok] Clipboard persistence is available for desktop sessions.");
	} else {
		puts("[optional] Install wl-clip-persist to keep copied content after applications close.");
	}
	doctor_portal();
	return ready;
}
