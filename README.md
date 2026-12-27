# fetch

A small system information fetch for [ELKS](https://github.com/ghaerr/elks), the
Embedded Linux Kernel Subset for 8086-class machines. It prints an ASCII logo
on the left and system specs on the right: OS and build, host, CPU, memory,
XMS, uptime, root disk usage, shell, terminal and a color bar.

The CPU is probed in userland (`cpu.S`) and reports 8088, 8086, V20, V30,
80188, 80186, 80286 or 80386+.

### Installation

On ELKS systems with EPT:
```
ept install fetch
```

### Usage

```
fetch [-in] [-c config] [-l logo] [-w width]
  -i         show network address
  -n         no color
  -c config  read config file instead of /etc/fetch.cfg
  -l logo    elk, text, none, or /path/to/file
  -w width   screen width in columns
```

Color is also turned off automatically when output isn't a terminal, when
`NO_COLOR` is set, or when `TERM` is `dumb`.

ELKS can't report the screen width, so 80 columns is assumed. On narrower
screens set `width`: the logo is then printed above the info if they don't fit
side by side, and the smaller `text` logo is used unless you chose another.

`-i` or `network=on` adds the IPv4 address, netmask and gateway of the running
network stack. They come from `ktcp` on the same machine and nothing is sent
over the network. A `ktcp` too old to report its netmask and gateway shows the
address only, after a delay of about two seconds.

### Configuration

Settings are read from `/etc/fetch.cfg` if it exists. Every setting is
optional; see `fetch.cfg` for a commented example.

| Key     | Values                                                   | Default   |
|---------|----------------------------------------------------------|-----------|
| `logo`  | `elk`, `text`, `none`, or a full path to a text file     | `elk`, or `text` if narrow |
| `color` | ANSI color `1`–`7`, or `off`                             | `4`       |
| `host`  | Machine name, replaces the kernel's machine string       | detected  |
| `cpu`   | CPU description, replaces the detected CPU type          | detected  |
| `width` | Screen width in columns, 20 or more                      | `80`      |
| `network` | `on` to show the network address, or `off`             | `off`     |

`color` sets the title, labels and any other logo. The built-in elk always has
its own colors, unless color is off.

### Credits

The network, narrow screen and `NO_COLOR` support was inspired by
[elksfetch](https://github.com/l00nix/elksfetch) and the `neofetch` in
[elkslodge](https://github.com/astrobleem/elkslodge).
