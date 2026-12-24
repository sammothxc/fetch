/*
 * fetch86 - system information fetch for ELKS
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

#define CFGFILE     "/etc/fetch.cfg"

#define SCREENW     79 /* never print in the last column */
#define GAP         4  /* spaces between logo and info */
#define MAXLOGO     20 /* max logo lines */
#define LOGOW       40 /* max logo width */
#define MAXINFO     18 /* max info lines */
#define VALW        64 /* max info value length */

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

static const char *labels[MAXINFO];
static char values[MAXINFO][VALW];
static int ninfo;

/* settings, from config file then command line */
static char cfg_logo[64] = "elk";
static char cfg_host[VALW];
static char cfg_cpu[VALW];
static int color = 3;           /* ANSI color 1-7, 0 = no color */

static void set_color(const char *s)
{
    if (!strcmp(s, "off") || !strcmp(s, "none"))
        color = 0;
    else
        color = atoi(s) & 7;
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
    } else if (!strcmp(cfg_logo, "text"))
        builtin = logo_text;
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
    int len;

    v = add_info(NULL);
    if (uname(&uts) < 0)
        strcpy(uts.nodename, "elks");
    sprintf(v, "%.20s@%.16s", user ? user : "user", uts.nodename);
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

static void info_kmem(void)
{
    struct mem_usage mu;
    unsigned int ds, off;
    unsigned long jiffies, secs;
    unsigned int days, hours, mins;
    char *v;
    int fd = open("/dev/kmem", O_RDONLY | O_ALT);

    if (fd < 0)
        return;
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
        lseek(fd, _MK_LP(ds, off), SEEK_SET) != -1 &&
        read(fd, &jiffies, sizeof(jiffies)) == sizeof(jiffies)) {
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

static const char colorbar[] = "";

static void info_colors(void)
{
    if (!color)
        return;
    add_info(NULL)[0] = '\0';
    add_info(NULL)[0] = '\0';
    add_info(colorbar)[0] = '\0';
}

static void print_all(void)
{
    int lines = logo_lines > ninfo ? logo_lines : ninfo;
    int indent = logo_width ? logo_width + GAP : 0;
    int i, room;

    putchar('\n');
    for (i = 0; i < lines; i++) {
        if (indent) {
            if (color)
                printf("\033[1;3%dm", color);
            printf("%-*s", indent, i < logo_lines ? logo[i] : "");
            if (color)
                printf("\033[0m");
        }
        if (i < ninfo) {
            room = SCREENW - indent;
            if (labels[i] == colorbar) {
                for (room = 0; room < 8; room++)
                    printf("\033[4%dm   ", room);
                printf("\033[0m");
                room = 0;
            } else if (labels[i]) {
                if (color)
                    printf("\033[1;3%dm%s\033[0m: ", color, labels[i]);
                else
                    printf("%s: ", labels[i]);
                room -= strlen(labels[i]) + 2;
            } else if (color && i == 0)
                printf("\033[1;3%dm", color);
            if (room > 0)
                printf("%.*s", room, values[i]);
            if (color && i == 0)
                printf("\033[0m");
        }
        putchar('\n');
    }
    putchar('\n');
}

static void usage(void)
{
    fprintf(stderr, "usage: fetch [-n] [-c config] [-l logo]\n"
        "  -n         no color\n"
        "  -c config  read config file instead of " CFGFILE "\n"
        "  -l logo    elk, text, none, or /path/to/file\n");
    exit(1);
}

int main(int argc, char **argv)
{
    char *opt_logo = NULL;
    char *opt_cfg = NULL;
    int opt_nocolor = 0;
    int c;

    while ((c = getopt(argc, argv, "nc:l:")) != -1) {
        switch (c) {
        case 'n': opt_nocolor = 1; break;
        case 'c': opt_cfg = optarg; break;
        case 'l': opt_logo = optarg; break;
        default:  usage();
        }
    }
    read_config(opt_cfg ? opt_cfg : CFGFILE, opt_cfg != NULL);
    if (opt_logo)
        copy(cfg_logo, opt_logo, sizeof(cfg_logo));
    if (opt_nocolor || !isatty(1))
        color = 0;

    load_logo();
    info_title();
    info_system();
    info_cpu();
    info_kmem();
    info_disk();
    info_env();
    info_colors();
    print_all();
    return 0;
}
