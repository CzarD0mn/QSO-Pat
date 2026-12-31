/* Filesystem locations (XDG base directories). Call paths_init() after
 * any change to the XDG_* environment variables. */
#ifndef ZL_PATHS_H
#define ZL_PATHS_H

void paths_init(void);
const char *path_config_dir(void);  /* ~/.config/qso-pat */
const char *path_config_file(void); /* ~/.config/qso-pat/config.json */
const char *path_state_dir(void);   /* ~/.local/state/qso-pat */
const char *path_log_dir(void);
const char *path_run_dir(void);
const char *path_pat_config(void);  /* ~/.config/pat/config.json */
const char *path_pat_mbox(void);    /* ~/.local/share/pat/mailbox */
const char *path_scripts_dir(void); /* helper install scripts */
void paths_ensure(void);

#endif
