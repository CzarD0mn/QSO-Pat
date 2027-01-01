/* Winlink Standard Forms (ICS, FEMA, Radiogram, state forms...) filled in
 * QSO-Pat's own screens, and Winlink catalog requests (weather,
 * propagation, gateway lists...).
 *
 * The forms are the ones Pat downloads (pat templates update) into its
 * Standard_Forms folder. Each form is a text template with Form:, To:,
 * Subject: and Msg: lines and <var name> fields; its HTML page is only read
 * for labels, defaults and choices. A filled form becomes the message Pat's
 * own web page would make: the same subject and body, and the
 * RMS_Express_Form_*.xml attachment Winlink Express shows the form from
 * (Pat's internal/forms/builder.go, MIT). */
#ifndef ZL_FORMS_H
#define ZL_FORMS_H

#include <stddef.h>
#include <time.h>

#include "util.h"

/* Pat's Standard_Forms folder (in its data folder). */
void forms_dir(char *out, size_t n);
/* The installed forms version (Standard_Forms_Version.dat), or "" if the
 * forms aren't downloaded. Returns 1 if installed. */
int forms_version(char *out, size_t n);
/* Sub-folders and form templates (*.txt) in dir, sorted, by name.
 * Returns how many entries in all. */
int forms_list(const char *dir, strv *folders, strv *forms);
/* Every form under dir whose name contains text (case ignored): relative
 * paths like "ICS USA Forms/ICS213 General Message.txt". */
int forms_search(const char *dir, const char *text, strv *out);

typedef struct {
    char *name;    /* lowercase, as Pat keys form values */
    char *label;   /* for the screen */
    char *value;   /* never NULL */
    int multiline; /* a text area: edit in the message editor */
    int hidden;    /* set by the form itself: not asked */
    strv options;  /* <select> choices, if any */
} ffield_t;

typedef struct {
    char *path, *title;           /* template file, its name without .txt */
    char *input_form;             /* the HTML form (labels, defaults) */
    char *display_form;           /* the viewer named in the XML */
    char *reply_template;
    char *to, *cc, *subject;      /* as written in the template */
    char *body;                   /* the template text after Msg: */
    int seqinc;                   /* Seqinc: total (0 = none) */
    int scripted;                 /* the HTML form's script writes the message:
                                   * every field is shown to fill in directly */
    ffield_t *f;
    int n;
} wform_t;

/* Read a template (and its HTML form, if found). 0, or -1 with why in err. */
int wform_load(const char *path, const char *forms_root, wform_t *f, char *err, size_t n);
void wform_free(wform_t *f);
ffield_t *wform_field(wform_t *f, const char *name); /* case ignored; NULL if none */
int wform_visible(const wform_t *f);                 /* fields to ask */

typedef struct {
    const char *call;          /* MsgSender / Callsign */
    const char *program;       /* ProgramVersion, e.g. "QSO-Pat 0.6.0" */
    const char *forms_version; /* Templateversion */
    const char *grid;          /* GridSquare (station locator), may be "" */
    time_t now;
    long seq;                  /* SeqNum after this form's Seqinc */
    int has_pos;               /* a GPS position for the GPS tags */
    double lat, lon;
} wform_ctx_t;

/* Today's date and time for the form's date/time fields that are empty. */
void wform_prefill(wform_t *f, time_t now);

typedef struct {
    char *to, *cc, *subject, *body;
    strv att_names, att_data; /* attachments: file name, contents */
} wform_msg_t;

/* The message the filled form makes. */
void wform_build(wform_t *f, const wform_ctx_t *c, wform_msg_t *m);
void wform_msg_free(wform_msg_t *m);

/* Pat's form sequence number (template-sequence-number.json): read, and
 * add to it. */
long forms_seq_get(void);
void forms_seq_add(long by);

/* ---- catalog requests ---------------------------------------------- */

typedef struct {
    const char *group;   /* "Weather", "Propagation", ... */
    const char *label;
    const char *to;      /* INQUIRY, QTH or query@saildocs.com */
    const char *subject;
    const char *body;    /* the catalog item code(s) or saildocs command */
} creq_t;

extern const creq_t CATALOG[];
extern const int CATALOG_COUNT;
/* The groups, in order, once each. */
int catalog_groups(const char **out, int max);

/* A saildocs GRIB request around a Maidenhead locator: "send gfs:..." with
 * the given half-size in degrees and products (e.g. "WIND,PRESS").
 * NULL if the locator isn't valid. */
char *grib_request(const char *locator, int half_deg, const char *products);
/* Maidenhead locator (4 or 6 characters) to the square's centre. 0 if valid. */
int locator_to_latlon(const char *loc, double *lat, double *lon);

#endif
