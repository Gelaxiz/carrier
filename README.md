# carrier

carrier by: gelaxiz

`carrier` is a small serial PPP host. An old computer dials this machine over a USB serial adapter and gets an IP address. The program is one standalone binary. Its settings, log, pid, and state stay in the same folder as the binary. It uses almost no CPU while it waits, and about 2 MB of memory.

## Source

The program is split so each part is easy to read:

- `main.c` is the command line
- `config.c` reads settings
- `devices.c` lists USB serial adapters
- `serial.c` opens the port and the pty
- `modem.c` answers Hayes commands and copies bytes
- `ppp.c` starts pppd
- `net.c` shares the internet, or keeps the call local
- `util.c` is the log and file paths

## Build

```
make
make check
```

You need `gcc`, `pppd`, and `iptables`.

## Run

```
./carrier
./carrier devices
./carrier setup
./carrier run
```

`./carrier` opens one list. Up and down move and stop at the ends. Left and right change the selected setting. Enter runs a command or types a value. Start keeps the menu on the left and puts the live server status on the right. The first q stops the server. The second q quits. Settings has the beginner choices: device, internet, and dns. Advanced settings holds the rest. Make default restores the original values. Internet on shares this computer's connection. Results open in a colored box instead of dumping onto the shell. `q` quits. The commands and `--options` still work without the menu.

`run` needs root because `pppd` creates the network interface. If you are not root, it asks for sudo. Root is not required for `devices`, `setup`, `config`, `dry-run`, or `self-test`.

Stop it with Ctrl+C, or from another terminal:

```
./carrier stop
./carrier status
```

If `ppp0` is already up, `run` refuses to start so it cannot take a call away from another program. `--force` overrides that.

## Full internet or local only

In `carrier.conf`:

```
net full
```

`full` masquerades the caller out through this computer's default route. On Windows, turn on "Use default gateway on remote network".

```
net local
```

`local` does not share the internet. The caller can reach only this computer. On Windows, turn that gateway checkbox off.

## Choose the USB device

```
./carrier devices
./carrier run --device ttyUSB0
./carrier run --device 0
./carrier run --device 067b:2303
```

`device auto` is the default. If more than one adapter is plugged in, pick one. The same keys work in `carrier.conf`.

## Settings

Edit `carrier.conf` in this folder, or pass the same names as flags.

| Key | Default | Meaning |
| --- | --- | --- |
| device | auto | `auto`, a tty name, an index, or a USB id |
| baud | 9600 | 300 through 115200 |
| local-ip | 10.99.0.1 | This computer |
| peer-ip | 10.99.0.2 | The caller |
| dns1, dns2 | 8.8.8.8 | DNS offered to the caller |
| mtu, mru | 576 | Packet size |
| net | full | `full` or `local` |
| auth | none | `none` or `pap` |
| user, password | guest | Used only when auth is pap |
| asyncmap | 0 | PPP async control-character map |
| vj, ccp, bsdcomp, deflate | no | Compression. Leave these off for Windows 98 |
| accomp, pcomp | yes | Address and protocol compression |
| echo | 0 | LCP echo interval in seconds. 0 is off |
| idle | 0 | Hang up after this many idle seconds. 0 is never |
| flow | none | `none` or `crtscts` |
| phone | any | Accept any dial string, or only this number |
| debug | no | Write PPP negotiation to the log |
| persist | yes | Stay running after a call ends |
| clamp-mss | yes | Clamp TCP MSS when net is full |
| max-minutes | 0 | Hang up after this many minutes. 0 is no limit |
| sudo | auto | Ask for sudo when root is required |
| sounds | no | `yes` appends a short dial-up beep to the mp3 when a call connects. `no` leaves that file alone |
| sound-file | auto | Mp3 path. `auto` uses an existing `modeemi.mp3` on the desktop, otherwise `modeemi.mp3` in this folder |

`--dir` stores the log and pid in another folder. `--config` reads a different file.

`sounds yes` is optional. On connect it appends a dial tone, digits, a ring, and the handshake squeal to the mp3. It does not open or create a desktop file unless that file is already there, or `sound-file` names it. The serial copy is not held up while the file is written.

## Windows setup

Run `./carrier setup` after you change the settings. It prints the steps with your addresses, DNS, and baud. The short version, for the defaults:

1. On this computer, start `./carrier run` and leave it running.
2. On Windows, open Control Panel, Modems, Add. Do not detect the modem. Choose Standard 9600 bps Modem and the COM port that is the cable to this computer.
3. Modem properties, Connection: clear "Wait for dial tone before dialing". Advanced, Extra settings: `ATX3`.
4. Dial-Up Networking, make a new connection. Phone number `1`. Server type PPP, TCP/IP only. Clear software compression, encrypted password, and log on to network.
5. TCP/IP settings: server assigned IP address. Primary DNS `8.8.8.8`. Secondary DNS `8.8.8.8`. For full internet, turn on "Use default gateway on remote network". For local only, turn it off.
6. With `auth none`, the username and password can be anything. With `auth pap`, use the user and password from `carrier.conf`.
7. Close any terminal program that has the COM port open, then dial.

This computer is `10.99.0.1`. Windows is `10.99.0.2`. A web server on this computer is `http://10.99.0.1/`.

## Files in this folder

- `carrier` is the binary
- `carrier.conf` is the settings
- `carrier.log` is the log
- `carrier.pid`, `carrier.state`, and `carrier.rules` exist while it runs
- `carrier.pap-secrets` is created only when auth is pap

## What it does not do

It does not rewrite PPP frames. It answers Hayes AT commands, then copies bytes to `pppd`. Compression is off by default because old Windows dial-up stacks drop the link when VJ or CCP is negotiated.
