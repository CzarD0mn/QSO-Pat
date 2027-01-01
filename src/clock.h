/* QSO-Pat - the time for forms and the status panel, from QSO-Zero's clock.
 * The system clock is never changed: QSO-Pat keeps an offset learned from
 * the GPS, else trusts the system clock (kept right by network time). */
#ifndef ZL_CLOCK_H
#define ZL_CLOCK_H

#include <time.h>

typedef enum { CLK_SYS = 0, CLK_NET, CLK_GPS } clk_source_t;

void clk_init(void);
double clk_now(void);  /* UTC seconds since the epoch, GPS-corrected when it can be */
time_t clk_time(void); /* the same, whole seconds */
double clk_mono(void); /* monotonic seconds */
void clk_gps_sample(double gps_utc, double mono_at_second);
double clk_offset(void); /* QSO-Pat's clock minus the system clock, seconds */
clk_source_t clk_source(void);
const char *clk_source_name(clk_source_t s); /* "GPS", "NET", "SYS" */
int clk_sys_synced(void);                    /* the kernel says network time keeps the clock */
/* How far off the system clock is, in whole seconds, when that matters: the
 * GPS has the time, network time doesn't keep the clock, and they differ by
 * 2 s or more (Pat dates messages by the system clock). 0 otherwise. */
long clk_sys_error(void);
/* How long GPS time counts after the last fix (default 600 s): the GPS
 * check interval plus a margin. */
void clk_set_hold(double seconds);

#endif
