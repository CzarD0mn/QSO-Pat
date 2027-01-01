/* From QSO-Zero's src/core/clock.c (same author). */
#include "clock.h"

#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <sys/timex.h>

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
/* corrected UTC = mono + g_base; g_base learned from the GPS */
static double g_base;
static int g_have_gps;
static double g_last_gps_mono = -1e9;
static double g_samples[16];
static int g_ns, g_si;

double clk_mono(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

static double sys_utc(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

void clk_init(void)
{
    pthread_mutex_lock(&g_lock);
    g_base = sys_utc() - clk_mono();
    g_have_gps = 0;
    g_ns = g_si = 0;
    g_last_gps_mono = -1e9;
    pthread_mutex_unlock(&g_lock);
}

static int cmpd(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

void clk_gps_sample(double gps_utc, double mono_at_second)
{
    double base = gps_utc - mono_at_second, tmp[16];
    pthread_mutex_lock(&g_lock);
    g_samples[g_si] = base;
    g_si = (g_si + 1) % 16;
    if (g_ns < 16) ++g_ns;
    for (int i = 0; i < g_ns; ++i) tmp[i] = g_samples[i];
    qsort(tmp, (size_t)g_ns, sizeof *tmp, cmpd);
    double med = tmp[g_ns / 2]; /* the median rejects late or early NMEA bursts */
    if (!g_have_gps || fabs(med - g_base) > 0.5) g_base = med;
    else g_base += 0.2 * (med - g_base);
    g_have_gps = 1;
    g_last_gps_mono = mono_at_second;
    pthread_mutex_unlock(&g_lock);
}

/* GPS time counts while it is fresh: g_hold seconds after the last fix (a
 * monotonic clock drifts a few ms an hour at most). */
static double g_hold = 600;
void clk_set_hold(double seconds) { g_hold = seconds; }
static int gps_fresh(void) { return g_have_gps && clk_mono() - g_last_gps_mono < g_hold; }

double clk_now(void)
{
    pthread_mutex_lock(&g_lock);
    int gps = gps_fresh();
    double b = g_base;
    pthread_mutex_unlock(&g_lock);
    return gps ? clk_mono() + b : sys_utc();
}

time_t clk_time(void) { return (time_t)floor(clk_now()); }

double clk_offset(void) { return clk_now() - sys_utc(); }

int clk_sys_synced(void)
{
    struct timex t = {0};
    int r = adjtimex(&t);
    return r >= 0 && r != TIME_ERROR && !(t.status & STA_UNSYNC);
}

clk_source_t clk_source(void)
{
    pthread_mutex_lock(&g_lock);
    int gps = gps_fresh();
    pthread_mutex_unlock(&g_lock);
    return gps ? CLK_GPS : clk_sys_synced() ? CLK_NET : CLK_SYS;
}

const char *clk_source_name(clk_source_t s) { return s == CLK_GPS ? "GPS" : s == CLK_NET ? "NET" : "SYS"; }

long clk_sys_error(void)
{
    if (clk_source() != CLK_GPS || clk_sys_synced()) return 0;
    double d = -clk_offset(); /* system minus true time: + = system clock fast */
    return fabs(d) >= 2 ? lround(d) : 0;
}
