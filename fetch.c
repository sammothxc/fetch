/*
 * fetch - system information fetch for ELKS
 *
 * Prints an ASCII logo on the left and system specs on the right.
 * Installed as /bin/fetch. Optional configuration is read from /etc/fetch.cfg
 */
#include <linuxmt/mem.h>
#include <linuxmt/segment.h>
#include <linuxmt/fs.h>
#include <arch/param.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/utsname.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <errno.h>

#define CFGFILE     "/etc/fetch.cfg"

#define MINWIDTH    20 /* narrowest screen supported */
#define MININFO     30 /* narrower than this, print the logo above the info */
#define GAP         4  /* spaces between logo and info */
#define MAXLOGO     20 /* max logo lines */
#define LOGOW       40 /* max logo width */
#define MAXINFO     18 /* max info lines */
#define VALW        64 /* max info value length */

/* ktcp's local configuration service, as used by ifconfig */
#define NETCONF_PORT    2
#define NS_GET_CONFIG   6
#define NET_TIMEOUT     2   /* seconds */

struct net_config {
    unsigned char ip[4];
    unsigned char netmask[4];
    unsigned char gateway[4];
    unsigned char hwaddr[6];
    char name[8];
};

int cpu_detect(void);

/* default logo, generated from logo.txt */
static const char *logo_elk[] = {
#include "logo.h"
    NULL
};

static const char *logo_text[] = {
    " _____ _     _  ______",
    "| ____| |   | |/ / ___|",
    "|  _| | |   | ' /\\___ \\",
    "| |___| |___| . \\ ___) |",
    "|_____|_____|_|\\_\\____/",
    NULL
};

static const char *cpu_names[] = {
    "Intel 8088", "Intel 8086", "NEC V20", "NEC V30",
    "Intel 80188", "Intel 80186", "Intel 80286", "80386 or later"
};

static char logo[MAXLOGO][LOGOW + 1];
static int logo_lines;
static int logo_width;
static int logo_is_elk;         /* built-in elk, drawn in its own colors */

static const char *labels[MAXINFO];
static char values[MAXINFO][VALW];
static int ninfo;

/* settings, from config file then command line */
static char cfg_logo[64];       /* empty = elk, or text on narrow screens */
static char cfg_host[VALW];
static char cfg_cpu[VALW];
static int color = 4;           /* ANSI color 1-7, 0 = no color */
static int network;             /* show network address */
static int screenw = 79;        /* usable columns, never print in the last one */

static void set_color(const char *s)
{
    if (!strcmp(s, "off") || !strcmp(s, "none"))
        color = 0;
    else
        color = atoi(s) & 7;
}

static void set_width(const char *s)
{
    int n = atoi(s);

    if (n >= MINWIDTH)
        screenw = n - 1;
}

static void copy(char *dst, const char *src, int size)
{
    strncpy(dst, src, size - 1);
    dst[size - 1] = '\0';
}

static char *trim(char *s)
{
    char *e;

    while (*s == ' ' || *s == '\t')
        s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\n' || e[-1] == '\r'))
        *--e = '\0';
    return s;
}

static void read_config(const char *path, int must_exist)
{
    char line[128];
    char *key, *val;
    FILE *fp = fopen(path, "r");

    if (!fp) {
        if (must_exist)
            perror(path);
        return;
    }
    while (fgets(line, sizeof(line), fp)) {
        key = trim(line);
        if (*key == '#' || !(val = strchr(key, '=')))
            continue;
        *val++ = '\0';
        key = trim(key);
        val = trim(val);
        if (!strcmp(key, "logo"))
            copy(cfg_logo, val, sizeof(cfg_logo));
        else if (!strcmp(key, "color"))
            set_color(val);
        else if (!strcmp(key, "host"))
            copy(cfg_host, val, sizeof(cfg_host));
        else if (!strcmp(key, "cpu"))
            copy(cfg_cpu, val, sizeof(cfg_cpu));
        else if (!strcmp(key, "width"))
            set_width(val);
        else if (!strcmp(key, "network"))
            network = !strcmp(val, "on");
    }
    fclose(fp);
}

static void add_logo_line(const char *s)
{
    int len;

    if (logo_lines >= MAXLOGO)
        return;
    copy(logo[logo_lines], s, LOGOW + 1);
    len = strlen(logo[logo_lines]);
    while (len > 0 && (logo[logo_lines][len - 1] == '\n' || logo[logo_lines][len - 1] == '\r'))
        logo[logo_lines][--len] = '\0';
    if (len > logo_width)
        logo_width = len;
    logo_lines++;
}

static void load_logo(void)
{
    const char **builtin = logo_elk;
    char line[128];
    FILE *fp;

    if (!strcmp(cfg_logo, "none"))
        return;
    if (cfg_logo[0] == '/') {
        if ((fp = fopen(cfg_logo, "r")) != NULL) {
            while (fgets(line, sizeof(line), fp))
                add_logo_line(line);
            fclose(fp);
            return;
        }
        perror(cfg_logo);
    } else if (!strcmp(cfg_logo, "text") || (!cfg_logo[0] && screenw < 25 + MININFO))
        builtin = logo_text;
    logo_is_elk = builtin == logo_elk;
    while (*builtin)
        add_logo_line(*builtin++);
}

/* returns the value buffer to fill in for a new info line */
static char *add_info(const char *label)
{
    if (ninfo >= MAXINFO)
        ninfo = MAXINFO - 1;
    labels[ninfo] = label;
    return values[ninfo++];
}

static void info_title(void)
{
    struct utsname uts;
    struct passwd *pw = getpwuid(getuid());
    char *user = pw ? pw->pw_name : getenv("USER");
    char *v, *p;
    char uid[12];
    int len;

    if (!user || !*user) {
        sprintf(uid, "uid%u", (unsigned int)getuid());
        user = uid;
    }
    v = add_info(NULL);
    if (uname(&uts) < 0)
        strcpy(uts.nodename, "elks");
    sprintf(v, "%.20s@%.16s", user, uts.nodename);
    len = strlen(v);
    p = add_info(NULL);
    memset(p, '-', len);
    p[len] = '\0';
}

static void info_system(void)
{
    struct utsname uts;

    if (uname(&uts) < 0)
        return;
    sprintf(add_info("OS"), "%.8s %.12s", uts.sysname, uts.release);
    sprintf(add_info("Build"), "%.48s", uts.version);
    copy(add_info("Host"), cfg_host[0] ? cfg_host : uts.machine, VALW);
}

static void info_cpu(void)
{
    char *v = add_info("CPU");

    if (cfg_cpu[0])
        copy(v, cfg_cpu, VALW);
    else
        strcpy(v, cpu_names[cpu_detect() & 7]);
}

/*
 * The timer interrupt can update jiffies halfway through a read, so read
 * it again until two reads in a row agree to within a second.
 */
static int read_jiffies(int fd, unsigned int ds, unsigned int off, unsigned long *jiffies)
{
    unsigned long prev;
    int i;

    for (i = 0; i < 4; i++) {
        prev = *jiffies;
        if (lseek(fd, _MK_LP(ds, off), SEEK_SET) == -1 ||
            read(fd, jiffies, sizeof(*jiffies)) != sizeof(*jiffies))
            return 0;
        if (i && *jiffies - prev <= HZ)
            return 1;
    }
    return 0;
}

static void info_kmem(void)
{
    struct mem_usage mu;
    unsigned int ds, off;
    unsigned long jiffies, secs;
    unsigned int days, hours, mins;
    char *v;
    int fd = open("/dev/kmem", O_RDONLY | O_ALT);

    if (fd < 0) {
        strcpy(add_info("Memory"), "unavailable (/dev/kmem)");
        return;
    }
    if (!ioctl(fd, MEM_GETUSAGE, &mu)) {
        sprintf(add_info("Memory"), "%uK / %uK", mu.main_used,
            mu.main_used + mu.main_free);
        v = add_info("XMS");
        if (mu.xms_used + mu.xms_free)
            sprintf(v, "%uK / %uK", mu.xms_used, mu.xms_used + mu.xms_free);
        else
            strcpy(v, "none");
    }
    /* MEM_GETJIFFADDR: the address of jiffies; ELKS dropped its alias MEM_GETUPTIME */
    if (!ioctl(fd, MEM_GETDS, &ds) && !ioctl(fd, MEM_GETJIFFADDR, &off) &&
        read_jiffies(fd, ds, off, &jiffies)) {
        secs = jiffies / HZ;
        days = secs / 86400L;
        secs %= 86400L;
        hours = secs / 3600;
        secs %= 3600;
        mins = secs / 60;
        v = add_info("Uptime");
        if (days)
            v += sprintf(v, "%ud ", days);
        if (days || hours)
            v += sprintf(v, "%uh ", hours);
        v += sprintf(v, "%um", mins);
        if (!days && !hours)
            sprintf(v, " %us", (unsigned int)(secs % 60));
    }
    close(fd);
}

static void info_disk(void)
{
    struct stat st;
    struct statfs sf;
    const char *type;

    if (stat("/", &st) < 0 || ustatfs(st.st_dev, &sf, 0) < 0)
        return;
    switch (sf.f_type) {
    case FST_MINIX: type = "minix"; break;
    case FST_MSDOS: type = "fat";   break;
    case FST_ROMFS: type = "romfs"; break;
    default:        type = "?";     break;
    }
    sprintf(add_info("Disk (/)"), "%ldK / %ldK (%s)",
        sf.f_blocks - sf.f_bfree, sf.f_blocks, type);
}

/* ask ktcp for its settings; versions before NS_GET_CONFIG never answer */
static int get_net_config(int fd, struct net_config *nc)
{
    static const char request[2] = { NS_GET_CONFIG, 0 };
    struct sockaddr_in addr;
    struct timeval tv;
    fd_set fds;

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(NETCONF_PORT);
    if (in_connect(fd, (struct sockaddr *)&addr, sizeof(addr), NET_TIMEOUT) < 0 ||
        write(fd, request, sizeof(request)) != sizeof(request))
        return 0;
    FD_ZERO(&fds);
    FD_SET(fd, &fds);
    tv.tv_sec = NET_TIMEOUT;
    tv.tv_usec = 0;
    return select(fd + 1, &fds, NULL, NULL, &tv) > 0 &&
        read(fd, nc, sizeof(*nc)) == sizeof(*nc);
}

static char *put_ip(char *v, const unsigned char *ip)
{
    return v + sprintf(v, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
}

/* everything here is answered by ktcp on this machine, nothing is sent out */
static void info_network(void)
{
    static const unsigned char none[4];
    struct sockaddr_in addr;
    struct net_config nc;
    socklen_t len = sizeof(addr);
    char *v = add_info("Network");
    int fd, i, bits, ok;

    strcpy(v, "unavailable");
    if ((fd = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
        if (errno == ENETDOWN)
            strcpy(v, "down");
        return;
    }
    memset(&nc, 0, sizeof(nc));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
        ok = get_net_config(fd, &nc);
        if (!ok) {
            /* older ktcp: the bound socket still knows our address */
            memset(&nc, 0, sizeof(nc));
            if (getsockname(fd, (struct sockaddr *)&addr, &len) == 0) {
                memcpy(nc.ip, &addr.sin_addr, sizeof(nc.ip));
                ok = 1;
            }
        }
        if (ok && !memcmp(nc.ip, none, sizeof(none)))
            strcpy(v, "no address");
        else if (ok) {
            v = put_ip(v, nc.ip);
            for (i = bits = 0; i < 32; i++)
                if (nc.netmask[i >> 3] & (0x80 >> (i & 7)))
                    bits++;
            if (bits)
                sprintf(v, "/%d", bits);
            if (memcmp(nc.gateway, none, sizeof(none)))
                put_ip(add_info("Gateway"), nc.gateway);
        }
    }
    close(fd);
}

static void info_env(void)
{
    char *s, *p;

    if ((s = getenv("SHELL")) != NULL && *s) {
        if ((p = strrchr(s, '/')) != NULL)
            s = p + 1;
        copy(add_info("Shell"), s, VALW);
    }
    if ((s = ttyname(0)) != NULL) {
        p = getenv("TERM");
        if (p && *p)
            sprintf(add_info("Terminal"), "%.30s (%.20s)", s, p);
        else
            copy(add_info("Terminal"), s, VALW);
    }
}

/* is the screen too narrow for the info to fit beside the logo? */
static int is_stacked(void)
{
    return logo_width && screenw - (logo_width + GAP) < MININFO;
}

static const char colorbar[] = "";

static void info_colors(void)
{
    if (!color)
        return;
    add_info(NULL)[0] = '\0';
    if (!is_stacked())          /* save a line, to fit on 25 */
        add_info(NULL)[0] = '\0';
    add_info(colorbar)[0] = '\0';
}

/*
 * Elk colors. The rows and columns match logo.txt, keep them in step.
 * Bright colors use 90-97, as the ELKS console drops bold on a color change.
 */
#define ELK_ANTLERS 5   /* rows of antlers at the top */
#define ELK_NOSEROW 9   /* first of 2 rows */
#define ELK_NOSECOL 9   /* first of 3 columns */

static int elk_color(int row, int col, int ch)
{
    if (row < ELK_ANTLERS)
        return 97;              /* white antlers */
    if (ch == '@')
        return 94;              /* blue eyes */
    if (row >= ELK_NOSEROW && row < ELK_NOSEROW + 2 &&
        col >= ELK_NOSECOL && col < ELK_NOSECOL + 3)
        return 33;              /* brown nose; use 91 for red */
    return 33;                  /* brown body */
}

static void print_elk_line(int row, int width)
{
    const char *s = row < logo_lines ? logo[row] : "";
    int col, c, last = 0;

    for (col = 0; s[col] && col < screenw; col++) {
        if (s[col] != ' ' && (c = elk_color(row, col, s[col])) != last)
            printf("\033[%dm", last = c);
        putchar(s[col]);
    }
    if (last)
        printf("\033[0m");
    for (; col < width; col++)
        putchar(' ');
}

static void print_logo_line(int i, int width)
{
    if (color && logo_is_elk) {
        print_elk_line(i, width);
        return;
    }
    if (color)
        printf("\033[1;3%dm", color);
    printf("%-*.*s", width, screenw, i < logo_lines ? logo[i] : "");
    if (color)
        printf("\033[0m");
}

/* control characters in a value could upset the terminal */
static void print_value(const char *s, int room)
{
    for (; *s && room > 0; s++, room--)
        putchar((unsigned char)*s < ' ' || *s == 0x7f ? '?' : *s);
}

static void print_info_line(int i, int room)
{
    int c;

    if (labels[i] == colorbar) {
        for (c = 0; c < 8 && room >= 3; c++, room -= 3)
            printf("\033[4%dm   ", c);
        printf("\033[0m");
        return;
    }
    if (labels[i]) {
        if (color)
            printf("\033[1;3%dm%s\033[0m: ", color, labels[i]);
        else
            printf("%s: ", labels[i]);
        room -= strlen(labels[i]) + 2;
    } else if (color && i == 0)
        printf("\033[1;3%dm", color);
    print_value(values[i], room);
    if (color && i == 0)
        printf("\033[0m");
}

static void print_all(void)
{
    int indent = logo_width ? logo_width + GAP : 0;
    int lines, i;

    putchar('\n');
    if (is_stacked()) {
        for (i = 0; i < logo_lines; i++) {
            print_logo_line(i, 0);
            putchar('\n');
        }
        putchar('\n');
        indent = logo_lines = 0;
    }
    lines = logo_lines > ninfo ? logo_lines : ninfo;
    for (i = 0; i < lines; i++) {
        if (indent)
            print_logo_line(i, indent);
        if (i < ninfo)
            print_info_line(i, screenw - indent);
        putchar('\n');
    }
    putchar('\n');
}

static void usage(void)
{
    fprintf(stderr, "usage: fetch [-in] [-c config] [-l logo] [-w width]\n"
        "  -i         show network address\n"
        "  -n         no color\n"
        "  -c config  read config file instead of " CFGFILE "\n"
        "  -l logo    elk, text, none, or /path/to/file\n"
        "  -w width   screen width in columns\n");
    exit(1);
}

int main(int argc, char **argv)
{
    char *opt_logo = NULL;
    char *opt_cfg = NULL;
    char *opt_width = NULL;
    char *term;
    int opt_network = 0;
    int opt_nocolor = 0;
    int c;

    while ((c = getopt(argc, argv, "inc:l:w:")) != -1) {
        switch (c) {
        case 'i': opt_network = 1; break;
        case 'n': opt_nocolor = 1; break;
        case 'c': opt_cfg = optarg; break;
        case 'l': opt_logo = optarg; break;
        case 'w':
            if (atoi(optarg) < MINWIDTH)
                usage();
            opt_width = optarg;
            break;
        default:  usage();
        }
    }
    read_config(opt_cfg ? opt_cfg : CFGFILE, opt_cfg != NULL);
    if (opt_logo)
        copy(cfg_logo, opt_logo, sizeof(cfg_logo));
    if (opt_width)
        set_width(opt_width);
    if (opt_network)
        network = 1;
    term = getenv("TERM");
    if (opt_nocolor || !isatty(1) || getenv("NO_COLOR") || (term && !strcmp(term, "dumb")))
        color = 0;

    load_logo();
    info_title();
    info_system();
    info_cpu();
    info_kmem();
    info_disk();
    if (network)
        info_network();
    info_env();
    info_colors();
    print_all();
    return 0;
}
