/* QSO-Pat application state shared by the screens. */
#ifndef ZL_ZL_H
#define ZL_ZL_H

#include "config.h"
#include "mailbox.h"
#include "modems.h"
#include "ui.h"

typedef struct {
    config_t cfg;
    /* Status cached by zl_refresh() so drawing never blocks. */
    svc_state_t svc[SVC_COUNT];
    int count_in, count_out;
    int displays;
    char display_names[64];
    int no_gps; /* demo mode and tests: leave the GPS alone */
} zl_t;

extern zl_t ZL;

void zl_refresh(void);     /* re-read modem, mailbox and display status */
void zl_gps_apply(void);  /* start, change or stop the GPS reader (gps.port) */
/* The GPS and clock in a few words, e.g. "GPS FN42ab, 7 sats" or "GPS: no
 * data from /dev/serial0"; "" with the GPS off. */
void zl_gps_status(char *b, size_t n);
/* The same, reading the GPS for up to secs seconds when the app isn't
 * reading it already (qso-pat doctor). */
void zl_gps_probe(char *b, size_t n, double secs);
void zl_save(void);        /* save settings, regenerate modem configs, sync Pat */
const char *zl_call(void); /* callsign or NOCALL */
int zl_layout_pref(void);
void zl_header(char *buf, size_t n);
void zl_sidebar(WINDOW *w, int h, int wd);

/* Screens */
screen_t *home_new(void);
screen_t *textview_new(const char *title, char *text); /* takes ownership */
screen_t *logview_new(int svc);
screen_t *folder_new(const char *folder);
screen_t *message_new(const char *path, const char *folder);
screen_t *compose_new(const char *to, const char *subject, const char *body);
screen_t *forms_new(void); /* Forms & requests */
screen_t *connect_new(void);
screen_t *session_new(const char *url, int service, int send_only);
screen_t *modems_new(void);
screen_t *setup_new(void);
screen_t *settings_new(void);
screen_t *audiodevs_new(void); /* scan sound devices, with filters */
screen_t *advanced_new(void);
screen_t *levels_new(int capture); /* audio in/out levels and input meter */
void first_run(void);
char *doctor_report(const config_t *c);
/* QSO-Pat was called ZeroLink until 0.5.0: is that package still installed?
 * (Only ours: another app, for phones, is also called zerolink.) */
int old_zerolink_installed(void);
#define OLD_ZEROLINK_NOTE "ZeroLink, QSO-Pat's old name, is still installed: sudo apt remove zerolink"
void edit_connect_tries(void); /* the connect.tries picker (Connect and Settings) */
void install_components(const char *const keys[], int n);
attr_t state_attr(svc_state_t s);

#endif
