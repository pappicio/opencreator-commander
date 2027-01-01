# OpenCreator Commander 0.5.0

Standalone OpenCreator plugin for the FlashForge Creator 5. Provides a browser file manager and an interactive terminal on the printer itself. It also runs in Tunneled mode because it does not depend on the External Host.

> **Disclaimer**
>
> This plugin is provided "as is", without warranty of any kind, express or implied. Whoever installs or uses it does so entirely at
> their own risk and under their own full responsibility. To the maximum extent permitted by law, the author accepts no
> liability of any kind for any damage, loss or injury, direct or indirect, to the printer, to prints, to property, to data or
> to people, arising from installing it, using it or not being able to use it. By installing it you accept these terms.

## Authentication

- Sign in with a **local Creator 5 Linux account username and password** (the same account credentials used for SSH password login).
- The backend verifies the local account password against `/etc/shadow`; it does not store credentials in its server configuration. This matches the local password used for SSH when sshd uses the system password database, but it does not invoke sshd/PAM.
- The terminal starts the account's configured login shell with that account's UID/GID and supplementary groups.
- File listing, upload, download, editing and file operations run with the authenticated account's filesystem permissions.
- Sessions use random HttpOnly cookies and expire after 30 minutes of inactivity.
- The login page can remember only the username, or username and password. If password saving is enabled, the browser explicitly warns that it stores the password unencrypted in that browser profile's local storage. Do not enable this on shared/untrusted computers.

**Note:** this validates local password credentials from `/etc/shadow`. Accounts configured for SSH key-only access or with a locked/disabled password cannot use password login here.

## LAN restriction

The HTTP server binds to `0.0.0.0` so LAN devices can reach it, but every request (including WebSocket terminal connections) is filtered server-side. The allow-list includes loopback and the RFC1918 private IPv4 ranges (`10.0.0.0/8`, `172.16.0.0/12`, and `192.168.0.0/16`). Requests from other networks are rejected. No `X-Forwarded-For` header is trusted. Do not expose port `8088` through WAN port forwarding or a public reverse proxy. The service uses HTTP (not HTTPS), so use it only on a trusted LAN; do not use it over untrusted Wi-Fi.


## Native build (required before installation)

The backend and helper commands are implemented in C. There is no Python runtime dependency.

Build on Ubuntu with the Ingenic XBurst2 cross-toolchain:

```bash
cd native
make CROSS_COMPILE=/home/ubuntu/ingenic-toolchain/mips-xburst2-linux-toolchain-r6.0.0/bin/mips-xburst2-linux-gnu-
```

The build creates `bin/commander`, the native MIPS little-endian executable used by the plugin. Build it before running `install.sh` or installing the plugin package. `make clean` removes the generated executable.

The executable links against the target system's `libcrypt`, `libutil`, pthread and math libraries. The installer does not install additional runtime libraries; if the firmware does not provide one, install the matching Entware package manually.

## Installation

After building `bin/commander`, include that target binary in the plugin ZIP and install the ZIP through the OpenCreator Plugin Manager. The installer intentionally does not download or install native runtime libraries. Once installation is complete, the plugin starts its web interface on port `8088`.

### Accessing the Web Interface

Open a browser on any device connected to the same local network as the printer and navigate to:

`http://PRINTER_IP:8088`

Replace `PRINTER_IP` with the current IP address of your FlashForge Creator 5.

For example:

`http://<CREATOR_IP>:8088`

The server listens on all network interfaces, so `127.0.0.1` is only suitable when accessing the interface directly from the printer itself.

## Features

- Full filesystem explorer, subject to the logged-in account's permissions.
- Drag-and-drop and multi-file upload (512 MB per file limit).
- Download, create folder, rename, move, delete and chmod.
- Text editor for files up to 2 MB.
- Interactive PTY terminal with ANSI colors, resize and multiple tabs.
- No dependency on Radxa/Raspberry/External Host.

## Runtime

- Default port: `8088` (set by the installer in `/usr/data/opencreator/commander/config.json`; if the port is omitted, the backend fallback is `8766`).
- Runtime config: `/usr/data/opencreator/commander/config.json`.
- Log: `/tmp/opencreator-commander.log`.
- Frontend terminal renderer currently loads xterm.js from a CDN, so the browser needs access to that CDN.

## Security notes

### 📝 Integrated File Editor

Edit text-based configuration files and scripts directly from the browser.

- Open and edit files without an external editor.
- Read-only mode for protected files.
- Save changes directly to the printer.
- Clear protection status indicators.
- Dedicated warning for permanently protected system files.
- Resizable and movable editor window.
- Editor window geometry is saved and restored across sessions and printer reboots.

Protected files cannot be saved through the Commander editor.

### ⌨️ Integrated SSH Terminal

A built-in terminal provides direct command-line access to the printer.

- Interactive SSH shell.
- Keyboard input and terminal focus support.
- Execute system commands without opening a separate SSH client.
- Convenient access alongside the Explorer.

The terminal operates as a normal SSH session. Commander-level read-only protection does not automatically restrict commands executed through the shell.

### 🛡️ Read-Only Protection System

One of the core features of OpenCreator Commander is its filesystem protection system.

Protection is enforced by the backend, not just by hiding or disabling interface controls.

#### Custom protection

Users can protect and unprotect files and directories directly from the Explorer.

- Enable read-only protection on individual files.
- Protect entire directories.
- Protection automatically applies to all descendants.
- Remove custom protection when needed.
- Protection settings persist across printer reboots.
- Custom protection is stored separately from the plugin configuration.

The backend checks filesystem operations before allowing modifications, preventing protected content from being changed through the Explorer and editor APIs.

Protected operations include:

- File and directory creation inside protected locations.
- Uploading files.
- Editing and saving files.
- Renaming and moving files or directories.
- Deleting files and directories.
- Changing permissions.

#### System protection

The backend permanently protects `/usr/prog/app_startup.sh` through the Commander filesystem and editor APIs. It does not mark the entire `/usr/prog/` directory read-only.

#### Permanent protection: `app_startup.sh`

`/usr/prog/app_startup.sh` receives an additional level of protection.

It is a permanently protected system file and cannot be unlocked through Commander.

**Protection characteristics:**

- Always marked as protected.
- Dedicated red visual indicator.
- Editor opens in read-only mode.
- Save operations are disabled.
- No custom unprotect action is available.
- Backend protection cannot be overridden through the normal Commander API.

The protection is enforced by Commander API operations only. A sufficiently privileged shell command can still modify the file; the integrated terminal does not apply Commander protection rules.

### 🎨 Settings and Customization

The Settings tab allows users to personalize the Commander interface without modifying its core configuration.

#### Custom colors

Configure the visual appearance of filesystem protection states:

- **RW:** Writable files and directories.
- **Custom RO:** User-protected files and directories.
- **System RO:** System-protected files and directories.
- **Permanent system file:** Always uses its dedicated red appearance.

Colors can be selected using color pickers and previewed immediately.

#### Font sizes

Adjust interface typography:

- General text.
- Labels.
- Buttons.

Changes are applied live in the interface, with a preview before saving.

#### Persistent settings

- Save customized settings to the printer.
- Restore default settings.
- Settings survive browser sessions and printer reboots.
- UI preferences are stored separately from protection rules and plugin configuration.

The permanent `app_startup.sh` warning color cannot be overridden by user customization.

### 🗑️ Safe Deletion Confirmation

Deletion operations include explicit confirmation warnings.

For files, the confirmation explains that deletion is permanent and cannot be undone.

For directories, the warning explicitly states that **all contents will be deleted**, including subdirectories and files.

This helps reduce the risk of accidental data loss.

### 🔐 Authentication

Commander provides an authenticated interface before granting access to its management features.

Optional credential remembering makes repeated access more convenient.

---

## Interface Overview

OpenCreator Commander is organized into three main sections:

| Section | Purpose |
|---|---|
| **Explorer** | Browse and manage the printer filesystem |
| **Terminal** | Execute commands through an integrated SSH shell |
| **Settings** | Customize colors and interface font sizes |

The interface uses visual indicators to make protection states immediately recognizable.

### Protection color scheme

| State | Appearance | Meaning |
|---|---|---|
| RW | Neutral | Writable |
| Custom RO | Orange | Protected by the user |
| System RO | Orange | Protected system area |
| Permanent RO | Red | Permanently protected system file |

The permanent protection of `app_startup.sh` takes precedence over all user-configurable colors.

---

## Languages

The interface is in English and Italian, and other languages can be added without touching the plugin. By default it follows the language of the browser; another one can be chosen in **Settings**.

A language is one JSON file, always Unicode (UTF-8). To add one:

1. **Settings > Download language**: download English.
2. Translate the texts, and set `code` (`fr`, `pt-BR`), `name` (`French`) and `native_name` (`Français`). What is between `{ }` stays as it is.
3. **Settings > Upload language**.

Uploaded languages are kept in `/usr/data/opencreator/commander/languages/`, outside the plugin folder: updates do not touch them, and they come before the ones of the plugin. Do not copy files by hand into `www/languages/` on the printer, they can stop the next update. Texts that are missing are shown in English. The languages of the plugin are in `www/languages/<code>.json`.

---

## Storage and Persistence

Commander keeps its data separate from the printer's existing OpenCreator configuration.

Main locations:

| Path | Purpose |
|---|---|
| `/usr/data/opencreator/plugins/opencreator-commander/` | Plugin files |
| `/usr/data/opencreator/commander/config.json` | Plugin configuration |
| `/usr/data/opencreator/commander/protected.json` | Custom read-only protection rules |
| `/usr/data/opencreator/commander/settings.json` | User interface preferences |
| `/usr/data/opencreator/commander/editor-window.json` | Editor window geometry |
| `/usr/data/opencreator/commander/language` | Chosen language (empty: the one of the browser) |
| `/usr/data/opencreator/commander/languages/` | Languages uploaded from the page |

User preferences and custom protection rules are stored on the printer, not just in the browser.

---

## Design Principles

OpenCreator Commander follows a few important principles:

- **Safety first:** protect critical system files against accidental modifications.
- **Independent operation:** provide filesystem management without depending on an external host.
- **Persistent configuration:** preserve user settings across sessions and reboots.
- **Clear visual feedback:** make writable and protected states easy to identify.
- **Separation of concerns:** keep interface preferences, custom protection rules and plugin configuration independent.
- **Direct access:** provide Explorer, editor and terminal functionality in one interface.

---

## Important Security Notes

OpenCreator Commander provides application-level read-only protection for filesystem operations performed through its Explorer and editor APIs.

The `/usr/prog/app_startup.sh` file has additional application-level protection in the Commander filesystem API.

These mechanisms serve different purposes:

- **Commander protection** controls operations performed through the plugin.
- **Permanent Commander protection** blocks normal Explorer/editor API changes to the designated startup file.

The integrated SSH terminal remains a privileged command-line environment. Custom Commander protection rules do not restrict direct shell commands.

This is an administrative tool. Any authenticated account can access files and commands allowed to that account. The root account therefore has full printer access. Use strong account passwords, keep the service LAN-only, and do not save passwords in shared browser profiles.

Always exercise care when modifying printer system files.

---

## Project

**OpenCreator Commander**  
An independent filesystem management and protection plugin for the FlashForge Creator 5.

Built to make printer filesystem management more convenient, customizable and safer.

## What it installs or checks

The OpenCreator plugins work together, so installing or updating any of them checks that these are present on both
machines, and installs the missing ones:

| Machine | Plugin | What it is for |
|---|---|---|
| Creator 5 (SoC) | [api-server](https://github.com/pappicio/api-server) | dashboard of the Creator, SoC / tunneled switch, sync with the SBC |
| SBC | [oc-plugin manager for SBC](https://github.com/pappicio/oc-plugin-manager-for-SBC-) | `oc-plugin` on the SBC: installs and starts its plugins |
| SBC | [oc-tunneled-mode-monitor](https://github.com/pappicio/oc-tunneled-mode-monitor) | dashboard of the SBC, SoC / tunneled switch, sync with the Creator |

The two machines find each other with OpenCreator's own link ([oc-plugin link](https://opencreatorcfw.github.io/cfw/rpi-klipper/link/)): mDNS is not needed any more. The plugins opencreator-mdns and oc-tunneled-mdns are removed when all the plugins on both machines are up to date.

For itself, this plugin also installs or checks:

- Entware packages: `tmux`, `htop`, `less`, `lsof`, `nano`, `vim-full`, `mc`, `tree`, `ncdu`, `iftop`, `iperf3`, `coreutils-ls`, `bash`, and newer ncurses libraries

- **At install** it asks if an SBC is connected. If yes, it asks IP address (suggested when the two are linked), user `[pi]`,
  SSH port `[22]` and password. Without an SBC, only the Creator side is installed.
- What is already there is updated only when its repository has a newer version; its settings stay. The password goes to `ssh` only and is not stored.
- **An update** asks for the other machine only if something is missing there or too old.
- If the other machine is off or the password is wrong, this plugin is installed all the same.
- During a print nothing of this is installed. To run the check later, from the plugin folder: `sh scripts/oc-peer.sh`
- **Uninstalling** removes only this plugin, never the ones in the table.
