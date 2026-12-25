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
fetch [-n] [-c config] [-l logo]
  -n         no color
  -c config  read config file instead of /etc/fetch.cfg
  -l logo    elk, text, none, or /path/to/file
```

Color is also turned off automatically when output isn't a terminal.

### Configuration

Settings are read from `/etc/fetch.cfg` if it exists. Every setting is
optional; see `fetch.cfg` for a commented example.

| Key     | Values                                                   | Default   |
|---------|----------------------------------------------------------|-----------|
| `logo`  | `elk`, `text`, `none`, or a full path to a text file     | `elk`     |
| `color` | ANSI color `1`–`7`, or `off`                             | `3`       |
| `host`  | Machine name, replaces the kernel's machine string       | detected  |
| `cpu`   | CPU description, replaces the detected CPU type          | detected  |