/* QSO-Pat - NMEA GPS reader, from QSO-Zero's (same author). It sets
 * QSO-Pat's clock (clock.h) and gives the position to forms.
 * CardputerZero: the Cap LoRa-1262 / LoRa868 GPS (ATGM336H, 115200 8N1 on
 * /dev/serial0, powered from a 5 V switch QSO-Pat turns on).
 * uConsole: the HackerGadgets AIO v2's GPS through gpsd, which shares it
 * with other programs; or any serial GPS. */
#ifndef ZL_GPS_H
#define ZL_GPS_H

#include <stddef.h>

typedef struct {
    int fix; /* a valid position */
    int sats;
    double lat, lon;
    char grid[7]; /* 6-character Maidenhead */
    double last_utc;
    int time_valid;
    double fix_mono; /* clk_mono() of the last fix */
} gps_state_t;

/* What the port is giving. A receiver sends every second even with no
 * satellites in view, so silence means no power, no receiver or the wrong
 * port. Judged over gps_quiet_s seconds. */
typedef enum { GPS_DATA_OK, GPS_DATA_NONE, GPS_DATA_BAD } gps_data_t;
extern double gps_quiet_s; /* 15; shorter in tests */

#define GPS_CAP_PORT "/dev/serial0"
#define GPS_CAP_POWER "/sys/class/leds/ext_5v_out/brightness"

/* dev: a serial port, "gpsd" (every GPS gpsd reads), "gpsd:/dev/ttyX" (only
 * that one) or "gpsd:host:port". Starts a reader thread. */
int gps_start(const char *dev, int baud);
void gps_stop(void);
int gps_running(void);
/* Check the GPS every poll_s seconds (0: read all the time). Each check
 * opens the port (or gpsd), waits for the time and a position (at most
 * 2 minutes), then closes it until the next one. Set before gps_start. */
void gps_set_interval(int poll_s);
int gps_idle(void); /* between checks */
const char *gps_device(void); /* what gps_start was given */
const char *gps_error(void);  /* why the last gps_start failed */
gps_data_t gps_data(void); /* between checks: what the last check got */
void gps_get(gps_state_t *out);

/* The GPS to use for the setting "auto": gpsd when it reads a GPS (the
 * uConsole's AIO v2, shared), else the CardputerZero cap's port when the cap
 * power switch exists, else "" (none). root is "" (tests: a fake root). */
void gps_auto(const char *root, char *dev, size_t n, int *baud);

/* The cap runs from a 5 V output that is off after boot. Switched on when
 * the port is the cap's, never off (another program may use the cap).
 * 1 = switched on, 0 = on already, -1 = no such switch, -2 = not allowed. */
int gps_power_on(const char *sw);

/* For tests: feed one NMEA line with its burst-start time; reset state. */
void gps_feed_line(const char *line, double mono_burst_start);
void gps_reset(void);
void latlon_to_grid(double lat, double lon, char out[7]);
/* Pat's position formats for form tags: style 0 "41.1234 -73.4567",
 * 1 "41.1234N 73.4567W", 2 "41-07.40N 073-27.40W". */
void gps_format(int style, double lat, double lon, char *out, size_t n);

#endif
