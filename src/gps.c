/* From QSO-Zero's src/gps/gps.c (same author): the same parser, cap power
 * switch and gpsd reader, with QSO-Pat's status text instead of a log. */
#include "gps.h"

#include "clock.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static pthread_t g_thr;
static volatile int g_run;
static int g_fd = -1;
static const double g_latency = 0.05; /* UTC second edge to the first NMEA byte (ATGM336H ~30-80 ms) */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static gps_state_t g_st;
static int g_burst_used;  /* one time sample per burst */
static char g_gpsd[96];   /* "host:port" when reading through gpsd, else "" */
static char g_gpsd_dev[96]; /* gpsd: only this GPS's sentences ("" = all) */
static char g_dev[128];
static char g_err[128];
static double g_rx_at, g_ok_at; /* last byte / last good sentence (or the start) */
static int g_cap;               /* reading the cap's GPS: its power is ours to switch on */
static int g_baud;
static int g_poll_s;             /* 0 = read all the time */
static volatile int g_idle;      /* between checks: port closed */
static gps_data_t g_last_data;   /* what the last check got */
static int g_poll_time;          /* this check has set the clock */
double gps_quiet_s = 15;

void gps_set_interval(int poll_s)
{
    g_poll_s = poll_s < 0 ? 0 : poll_s;
    clk_set_hold(g_poll_s ? g_poll_s + 300 : 600);
}
int gps_idle(void) { return g_idle; }

const char *gps_error(void) { return g_err; }
const char *gps_device(void) { return g_dev; }
int gps_running(void) { return g_run; }

gps_data_t gps_data(void)
{
    if (g_run && g_idle) return g_last_data;
    pthread_mutex_lock(&g_lock);
    double now = clk_mono(), rx = now - g_rx_at, ok = now - g_ok_at;
    pthread_mutex_unlock(&g_lock);
    return !g_run ? GPS_DATA_OK : rx > gps_quiet_s ? GPS_DATA_NONE : ok > gps_quiet_s ? GPS_DATA_BAD : GPS_DATA_OK;
}

int gps_power_on(const char *sw)
{
    char b[16] = "";
    int fd = open(sw, O_RDONLY);
    if (fd < 0) return errno == EACCES ? -2 : -1;
    ssize_t r = read(fd, b, sizeof b - 1);
    close(fd);
    if (r > 0 && atoi(b) > 0) return 0;
    fd = open(sw, O_WRONLY);
    if (fd < 0) return -2;
    r = write(fd, "1", 1);
    close(fd);
    return r == 1 ? 1 : -2;
}

/* the cap's port, by any of its names (/dev/serial0, /dev/ttyS0, gpsd:/dev/ttyS0)? */
static int is_cap_port(const char *dev)
{
    char a[PATH_MAX], b[PATH_MAX];
    if (!strncmp(dev, "gpsd:/", 6)) dev += 5;
    return !access(GPS_CAP_POWER, F_OK) && realpath(dev, a) && realpath(GPS_CAP_PORT, b) && !strcmp(a, b);
}

static void cap_power(void)
{
    if (gps_power_on(GPS_CAP_POWER) == -2)
        snprintf(g_err, sizeof g_err, "cap power is off and can't be switched on (gpio group?)");
}

void latlon_to_grid(double lat, double lon, char g[7])
{
    double x = lon + 180.0, y = lat + 90.0;
    if (x < 0) x = 0;
    if (x >= 360) x = 359.9999;
    if (y < 0) y = 0;
    if (y >= 180) y = 179.9999;
    g[0] = (char)('A' + (int)(x / 20));
    g[1] = (char)('A' + (int)(y / 10));
    g[2] = (char)('0' + (int)fmod(x / 2, 10));
    g[3] = (char)('0' + (int)fmod(y, 10));
    g[4] = (char)('a' + (int)fmod(x * 12, 24));
    g[5] = (char)('a' + (int)fmod(y * 24, 24));
    g[6] = 0;
}

void gps_format(int style, double lat, double lon, char *out, size_t n)
{
    char ns = lat >= 0 ? 'N' : 'S', ew = lon >= 0 ? 'E' : 'W';
    double alat = fabs(lat), alon = fabs(lon);
    if (style == 0) snprintf(out, n, "%.4f %.4f", lat, lon);
    else if (style == 1) snprintf(out, n, "%.4f%c %.4f%c", alat, ns, alon, ew);
    else {
        int ld = (int)alat, od = (int)alon;
        snprintf(out, n, "%02d-%05.2f%c %03d-%05.2f%c", ld, (alat - ld) * 60, ns, od, (alon - od) * 60, ew);
    }
}

static int nmea_checksum_ok(const char *s)
{
    if (*s != '$') return 0;
    const char *star = strchr(s, '*');
    if (!star) return 0;
    unsigned cs = 0;
    for (const char *p = s + 1; p < star; ++p) cs ^= (unsigned char)*p;
    return (unsigned)strtoul(star + 1, NULL, 16) == cs;
}

static int fields(char *s, char **f, int max)
{
    int n = 0;
    f[n++] = s;
    for (char *p = s; *p && n < max; ++p)
        if (*p == ',' || *p == '*') {
            *p = 0;
            f[n++] = p + 1;
        }
    return n;
}

static double nmea_deg(const char *v, const char *hemi)
{
    if (!*v) return NAN;
    double d = atof(v);
    int deg = (int)(d / 100);
    double r = deg + (d - deg * 100) / 60.0;
    if (*hemi == 'S' || *hemi == 'W') r = -r;
    return r;
}

static time_t utc_mktime(int y, int mo, int d, int h, int mi, int s)
{
    struct tm tm = {0};
    tm.tm_year = y - 1900;
    tm.tm_mon = mo - 1;
    tm.tm_mday = d;
    tm.tm_hour = h;
    tm.tm_min = mi;
    tm.tm_sec = s;
    return timegm(&tm);
}

static int two(const char *s) { return (s[0] - '0') * 10 + s[1] - '0'; }

void gps_feed_line(const char *line, double burst_start)
{
    if (!nmea_checksum_ok(line)) return;
    char buf[128];
    snprintf(buf, sizeof buf, "%s", line + 1);
    char *f[24];
    int n = fields(buf, f, 24);
    if (strlen(f[0]) < 5) return;
    const char *type = f[0] + 2; /* skip the talker: GP, GN, BD */
    pthread_mutex_lock(&g_lock);
    g_ok_at = clk_mono();
    if (!strcmp(type, "RMC") && n >= 10) {
        /* hhmmss.ss, A/V, lat, N, lon, E, speed, course, ddmmyy */
        int valid = f[2][0] == 'A';
        if (strlen(f[1]) >= 6 && strlen(f[9]) == 6) {
            double frac = strlen(f[1]) > 6 ? atof(f[1] + 6) : 0.0;
            double utc = (double)utc_mktime(2000 + two(f[9] + 4), two(f[9] + 2), two(f[9]), two(f[1]),
                                            two(f[1] + 2), two(f[1] + 4)) + frac;
            g_st.last_utc = utc;
            g_st.time_valid = valid;
            if (valid && !g_burst_used && burst_start > 0) {
                g_burst_used = 1;
                g_poll_time = 1;
                pthread_mutex_unlock(&g_lock);
                clk_gps_sample(utc, burst_start - g_latency);
                pthread_mutex_lock(&g_lock);
            }
        }
        if (valid) {
            double la = nmea_deg(f[3], f[4]), lo = nmea_deg(f[5], f[6]);
            if (!isnan(la) && !isnan(lo)) {
                g_st.lat = la;
                g_st.lon = lo;
                g_st.fix = 1;
                g_st.fix_mono = clk_mono();
                latlon_to_grid(la, lo, g_st.grid);
            }
        } else g_st.fix = 0;
    } else if (!strcmp(type, "GGA") && n >= 8) g_st.sats = atoi(f[7]);
    pthread_mutex_unlock(&g_lock);
}

void gps_reset(void)
{
    pthread_mutex_lock(&g_lock);
    memset(&g_st, 0, sizeof g_st);
    g_burst_used = 0;
    pthread_mutex_unlock(&g_lock);
}

static int open_serial(const char *dev, int baud)
{
    int fd = open(dev, O_RDONLY | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        int e = errno;
        snprintf(g_err, sizeof g_err, "%s",
                 e == EBUSY    ? "in use by another program (gpsd? choose GPS: gpsd)"
                 : e == EACCES ? "permission denied (dialout group?)"
                 : e == ENOENT ? "not there (unplugged?)"
                               : strerror(e));
        return -1;
    }
    struct termios t;
    tcgetattr(fd, &t);
    cfmakeraw(&t);
    speed_t sp = baud == 4800    ? B4800
                 : baud == 9600  ? B9600
                 : baud == 19200 ? B19200
                 : baud == 38400 ? B38400
                 : baud == 57600 ? B57600
                                 : B115200;
    cfsetispeed(&t, sp);
    cfsetospeed(&t, sp);
    t.c_cflag |= CLOCAL | CREAD;
    tcsetattr(fd, TCSANOW, &t);
    tcflush(fd, TCIFLUSH);
    return fd;
}

static int tcp_connect(const char *hostport, int nonblock_ms)
{
    char host[80] = "127.0.0.1", port[16] = "2947";
    if (*hostport) {
        const char *c = strrchr(hostport, ':');
        if (c) {
            snprintf(host, sizeof host, "%.*s", (int)(c - hostport), hostport);
            snprintf(port, sizeof port, "%s", c + 1);
        } else snprintf(host, sizeof host, "%s", hostport);
    }
    struct addrinfo hint = {.ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM}, *res;
    if (getaddrinfo(host, port, &hint, &res)) return -1;
    int fd = -1;
    for (struct addrinfo *ai = res; ai && fd < 0; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, 0);
        if (fd < 0) continue;
        if (nonblock_ms) {
            fcntl(fd, F_SETFL, O_NONBLOCK);
            if (connect(fd, ai->ai_addr, ai->ai_addrlen) && errno != EINPROGRESS) {
                close(fd);
                fd = -1;
                continue;
            }
            struct pollfd p = {.fd = fd, .events = POLLOUT};
            int err = 0;
            socklen_t el = sizeof err;
            if (poll(&p, 1, nonblock_ms) != 1 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) || err) {
                close(fd);
                fd = -1;
            }
        } else if (connect(fd, ai->ai_addr, ai->ai_addrlen)) {
            close(fd);
            fd = -1;
        }
    }
    freeaddrinfo(res);
    return fd;
}

/* gpsd owns the port and shares the GPS; it sends us the raw NMEA, which goes
 * through the same parser as a serial GPS. */
static int gpsd_connect(const char *hostport)
{
    int fd = tcp_connect(hostport, 0);
    if (fd < 0) return -1;
    char w[200];
    if (g_gpsd_dev[0]) snprintf(w, sizeof w, "?WATCH={\"enable\":true,\"nmea\":true,\"device\":\"%s\"};\n", g_gpsd_dev);
    else snprintf(w, sizeof w, "?WATCH={\"enable\":true,\"nmea\":true};\n");
    if (write(fd, w, strlen(w)) != (ssize_t)strlen(w)) {
        close(fd);
        return -1;
    }
    fcntl(fd, F_SETFL, O_NONBLOCK);
    return fd;
}

/* how many GPS units gpsd is reading now (?DEVICES), quickly; -1 = no gpsd */
static int gpsd_device_count(void)
{
    int fd = tcp_connect("", 300);
    if (fd < 0) return -1;
    const char *q = "?DEVICES;\n";
    if (write(fd, q, strlen(q)) != (ssize_t)strlen(q)) {
        close(fd);
        return -1;
    }
    char buf[4096];
    size_t got = 0;
    double t0 = clk_mono();
    const char *d = NULL;
    while (got < sizeof buf - 1 && clk_mono() - t0 < 0.6) {
        struct pollfd p = {.fd = fd, .events = POLLIN};
        if (poll(&p, 1, 100) != 1) continue;
        ssize_t r = read(fd, buf + got, sizeof buf - 1 - got);
        if (r <= 0) break;
        got += (size_t)r;
        buf[got] = 0;
        if ((d = strstr(buf, "\"class\":\"DEVICES\"")) && strstr(d, "]}")) break;
    }
    close(fd);
    buf[got] = 0;
    d = strstr(buf, "\"class\":\"DEVICES\"");
    if (!d) return 0;
    int n = 0;
    for (const char *s = d; (s = strstr(s, "\"path\":\"")); s += 8) n++;
    return n;
}

void gps_auto(const char *root, char *dev, size_t n, int *baud)
{
    char p[PATH_MAX];
    *baud = 115200;
    if (!*root && gpsd_device_count() > 0) {
        snprintf(dev, n, "gpsd");
        return;
    }
    snprintf(p, sizeof p, "%s%s", root, GPS_CAP_POWER);
    if (!access(p, F_OK)) {
        snprintf(dev, n, "%s", GPS_CAP_PORT);
        return;
    }
    *dev = 0;
}

static int open_source(void);

/* A check is over: close the port until the next one. */
static void end_check(void)
{
    gps_data_t d = gps_data();
    pthread_mutex_lock(&g_lock);
    if (!g_poll_time) g_st.fix = 0; /* no fix this time */
    pthread_mutex_unlock(&g_lock);
    g_last_data = d;
    if (g_fd >= 0) close(g_fd);
    g_fd = -1;
    g_idle = 1;
}

static void *gps_thread(void *arg)
{
    (void)arg;
    char line[160];
    size_t ll = 0;
    double burst = 0, last_byte = 0, retry_at = 0, power_at = clk_mono();
    double check_at = clk_mono(), next_check = 0;
    while (g_run) {
        if (g_idle) { /* between checks */
            if (clk_mono() < next_check) {
                usleep(200000);
                continue;
            }
            g_poll_time = 0;
            pthread_mutex_lock(&g_lock);
            g_rx_at = g_ok_at = check_at = clk_mono();
            pthread_mutex_unlock(&g_lock);
            ll = 0;
            if (g_cap) cap_power();
            g_idle = 0;
            if (open_source() < 0) { /* try again at the next check */
                g_last_data = GPS_DATA_NONE;
                g_idle = 1;
                next_check = check_at + g_poll_s;
                continue;
            }
        }
        if (g_poll_s) { /* a check ends with the time and a position, or after 2 minutes */
            gps_state_t s;
            gps_get(&s);
            double now = clk_mono();
            if ((g_poll_time && s.fix && (s.sats || now - check_at > 3)) || now - check_at > 120 ||
                (now - check_at > gps_quiet_s && gps_data() == GPS_DATA_NONE)) {
                end_check();
                next_check = check_at + g_poll_s;
                continue;
            }
        }
        if (gps_data() == GPS_DATA_NONE) { /* silent: the last fix no longer stands */
            pthread_mutex_lock(&g_lock);
            g_st.fix = g_st.time_valid = g_st.sats = 0;
            pthread_mutex_unlock(&g_lock);
            if (g_cap && clk_mono() - power_at > 2 * gps_quiet_s) {
                power_at = clk_mono();
                cap_power(); /* another program switched it off */
            }
        }
        if (g_fd < 0 && !g_gpsd[0]) { /* the serial port failed to reopen */
            usleep(200000);
            continue;
        }
        if (g_fd < 0) { /* gpsd went away: reconnect every 5 s */
            if (clk_mono() < retry_at) {
                usleep(200000);
                continue;
            }
            g_fd = gpsd_connect(g_gpsd);
            if (g_fd < 0) {
                retry_at = clk_mono() + 5;
                continue;
            }
        }
        struct pollfd p = {.fd = g_fd, .events = POLLIN};
        if (poll(&p, 1, 200) <= 0) continue;
        char buf[256];
        ssize_t r = read(g_fd, buf, sizeof buf);
        double now = clk_mono();
        if (r == 0 && g_gpsd[0]) { /* gpsd closed the connection */
            close(g_fd);
            g_fd = -1;
            retry_at = now + 5;
            ll = 0;
            continue;
        }
        if (r <= 0) continue;
        /* a gap of more than 300 ms starts a new once-a-second burst */
        if (now - last_byte > 0.3) {
            burst = now;
            g_burst_used = 0;
        }
        last_byte = now;
        pthread_mutex_lock(&g_lock);
        g_rx_at = now;
        pthread_mutex_unlock(&g_lock);
        for (ssize_t i = 0; i < r; ++i) {
            char c = buf[i];
            if (c == '\n' || c == '\r') {
                if (ll) {
                    line[ll] = 0;
                    gps_feed_line(line, burst);
                    ll = 0;
                }
            } else if (ll < sizeof line - 1) line[ll++] = c;
        }
    }
    return NULL;
}

/* open the serial port or connect to gpsd, as gps_start set up */
static int open_source(void)
{
    if (g_gpsd[0]) {
        g_fd = gpsd_connect(g_gpsd);
        if (g_fd < 0) snprintf(g_err, sizeof g_err, "gpsd not answering on %s", g_gpsd);
    } else g_fd = open_serial(g_dev, g_baud);
    return g_fd < 0 ? -1 : 0;
}

int gps_start(const char *dev, int baud)
{
    gps_stop();
    g_err[0] = 0;
    snprintf(g_dev, sizeof g_dev, "%s", dev);
    if (!*dev) return -1;
    g_rx_at = g_ok_at = clk_mono();
    g_cap = is_cap_port(dev);
    if (g_cap) cap_power();
    g_gpsd[0] = g_gpsd_dev[0] = 0;
    g_baud = baud;
    g_idle = 0;
    g_poll_time = 0;
    g_last_data = GPS_DATA_OK;
    if (!strncmp(dev, "gpsd", 4) && (dev[4] == 0 || dev[4] == ':')) {
        if (dev[4] == ':' && dev[5] == '/') {
            snprintf(g_gpsd_dev, sizeof g_gpsd_dev, "%s", dev + 5);
            snprintf(g_gpsd, sizeof g_gpsd, "127.0.0.1:2947");
        } else snprintf(g_gpsd, sizeof g_gpsd, "%s", dev[4] == ':' ? dev + 5 : "127.0.0.1:2947");
    }
    if (open_source() < 0) return -1;
    g_run = 1;
    if (pthread_create(&g_thr, NULL, gps_thread, NULL)) {
        g_run = 0;
        close(g_fd);
        g_fd = -1;
        snprintf(g_err, sizeof g_err, "no thread");
        return -1;
    }
    return 0;
}

void gps_stop(void)
{
    if (!g_run) return;
    g_run = 0;
    pthread_join(g_thr, NULL);
    if (g_fd >= 0) close(g_fd);
    g_fd = -1;
    g_idle = 0;
    gps_reset();
}

void gps_get(gps_state_t *out)
{
    pthread_mutex_lock(&g_lock);
    *out = g_st;
    pthread_mutex_unlock(&g_lock);
}
