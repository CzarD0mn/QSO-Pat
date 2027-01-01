/* Forms & requests: Winlink Standard Forms filled field by field, and
 * Winlink catalog requests, posted to Pat's outbox. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "about.h"
#include "clock.h"
#include "forms.h"
#include "gps.h"
#include "pat.h"
#include "paths.h"
#include "zl.h"

#ifndef ZL_VERSION
#define ZL_VERSION "?"
#endif

static void program_version(char *out, size_t n)
{
    char base[32];
    about_base_version(ZL_VERSION, base, sizeof base);
    snprintf(out, n, "QSO-Pat %s", base);
}

/* Post to Pat's outbox; attachments are written to a temporary folder
 * under their own names (Pat names each by its file name). */
static int post(const char *to_text, const char *cc_text, const char *subject, const char *body,
                const strv *att_names, const strv *att_data, char *msg, size_t n)
{
    strv to, cc, files;
    sv_init(&to);
    sv_init(&cc);
    sv_init(&files);
    split_addresses(to_text, &to);
    split_addresses(cc_text ? cc_text : "", &cc);
    char dir[ZL_PATH] = "";
    int rc = -1;
    if (att_names && att_names->n) {
        snprintf(dir, sizeof dir, "%s/form-XXXXXX", path_run_dir());
        paths_ensure();
        if (!mkdtemp(dir)) {
            snprintf(msg, n, "can't make a folder for the form's attachments");
            goto out;
        }
        for (int i = 0; i < att_names->n; i++) {
            char p[ZL_PATH];
            path_join(p, sizeof p, dir, att_names->v[i]);
            if (write_file(p, att_data->v[i], strlen(att_data->v[i]), 0644)) {
                snprintf(msg, n, "can't write %s", p);
                goto out;
            }
            sv_push(&files, p);
        }
    }
    rc = pat_compose_files(&to, subject, body, &cc, 0, &files, msg, n);
out:
    for (int i = 0; i < files.n; i++) unlink(files.v[i]);
    if (*dir) rmdir(dir);
    sv_free(&to);
    sv_free(&cc);
    sv_free(&files);
    return rc;
}

/* ---- a form, field by field ---------------------------------------- */

typedef struct {
    screen_t s;
    listpos_t p;
    wform_t f;
    int *vis, nvis; /* indexes of the fields to ask */
    int changed;
} formfill_t;

#define HINT_FORM "Enter:edit p:preview s:post esc:back"

static void form_context(formfill_t *x, wform_ctx_t *c, char *prog, size_t pn, char *ver, size_t vn)
{
    program_version(prog, pn);
    if (!forms_version(ver, vn)) scopy(ver, vn, "unknown");
    c->call = zl_call();
    c->program = prog;
    c->forms_version = ver;
    c->grid = cfg_str(&ZL.cfg, "station.locator", "");
    c->now = clk_time(); /* GPS time when there is a fix */
    c->seq = forms_seq_get() + x->f.seqinc;
    gps_state_t g;
    gps_get(&g);
    c->has_pos = g.fix;
    c->lat = g.lat;
    c->lon = g.lon;
}

static void formfill_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    formfill_t *x = (formfill_t *)s;
    list_fix(&x->p, x->nvis, h);
    int lw = ui_large() ? (wd > 90 ? 40 : wd / 2) : wd;
    for (int r = 0; r < h && x->p.top + r < x->nvis; r++) {
        int i = x->p.top + r;
        ffield_t *f = &x->f.f[x->vis[i]];
        char val[256];
        scopy(val, sizeof val, f->value);
        for (char *c = val; *c; c++)
            if (*c == '\n') *c = ' ';
        if (ui_large()) {
            draw_row(w, r, 0, lw, f->label, NULL, 0, i == x->p.sel);
            put_fill(w, r, lw + 1, wd - lw - 1, *val ? val : f->multiline ? "(text)" : "", *val ? A_NORMAL : A(C_DIM, 0));
        } else {
            char lab[48];
            snprintf(lab, sizeof lab, "%.*s", wd / 2, f->label);
            draw_row(w, r, 0, wd, lab, *val ? val : "", A(C_DIM, 0), i == x->p.sel);
        }
    }
}

static void edit_field(formfill_t *x, ffield_t *f)
{
    char *v = NULL;
    if (f->options.n) {
        int cur = 0;
        const char **o = xcalloc((size_t)f->options.n, sizeof *o);
        for (int i = 0; i < f->options.n; i++) {
            o[i] = *f->options.v[i] ? f->options.v[i] : "(none)";
            if (!strcmp(f->options.v[i], f->value)) cur = i;
        }
        int c = ui_choose(f->label, (const char *const *)o, f->options.n, cur);
        free(o);
        if (c < 0) return;
        v = xstrdup(f->options.v[c]);
    } else if (f->multiline) {
        v = ui_edit(f->label, f->value);
    } else {
        v = ui_prompt(f->label, f->value, 0);
    }
    if (!v) return;
    free(f->value);
    f->value = v;
    x->changed = 1;
}

static char *preview_text(formfill_t *x)
{
    wform_ctx_t c;
    char prog[48], ver[32];
    form_context(x, &c, prog, sizeof prog, ver, sizeof ver);
    wform_msg_t m;
    wform_build(&x->f, &c, &m);
    sbuf b;
    sb_init(&b);
    sb_printf(&b, "To: %s\n", *m.to ? m.to : "(asked when you post)");
    if (*m.cc) sb_printf(&b, "Cc: %s\n", m.cc);
    sb_printf(&b, "Subject: %s\n", m.subject);
    for (int i = 0; i < m.att_names.n; i++) sb_printf(&b, "Attached: %s\n", m.att_names.v[i]);
    sb_printf(&b, "\n%s", m.body);
    wform_msg_free(&m);
    return sb_steal(&b);
}

static void post_form(formfill_t *x)
{
    wform_ctx_t c;
    char prog[48], ver[32];
    form_context(x, &c, prog, sizeof prog, ver, sizeof ver);
    wform_msg_t m;
    wform_build(&x->f, &c, &m);
    char *to = ui_prompt("To", m.to, PROMPT_UPPER);
    if (!to || !*str_trim(to)) {
        free(to);
        wform_msg_free(&m);
        if (to) ui_notify("Not posted: no recipient");
        return;
    }
    char q[512], res[256];
    snprintf(q, sizeof q, "Post \"%s\" to %s? It goes in the outbox; Connect sends it.", m.subject, str_trim(to));
    if (ui_confirm(q, x->f.title)) {
        if (post(to, m.cc, m.subject, m.body, &m.att_names, &m.att_data, res, sizeof res) == 0) {
            forms_seq_add(x->f.seqinc);
            zl_refresh();
            ui_notify("Posted to the outbox");
            x->changed = 0;
            ui_pop();
        } else {
            ui_message(res, "Not posted");
        }
    }
    free(to);
    wform_msg_free(&m);
}

static int formfill_key(screen_t *s, int k)
{
    formfill_t *x = (formfill_t *)s;
    int h, w;
    ui_main_size(&h, &w);
    if (list_nav(&x->p, x->nvis, k, h)) return 1;
    if (key_enter(k) && x->nvis) {
        edit_field(x, &x->f.f[x->vis[x->p.sel]]);
        return 1;
    }
    if (k == 'p') {
        ui_push(textview_new(x->f.title, preview_text(x)));
        return 1;
    }
    if (k == 's') {
        post_form(x);
        return 1;
    }
    if (key_back(k) && x->changed && !ui_confirm("Leave this form? What you filled in is lost.", x->f.title)) return 1;
    return 0;
}

static void formfill_destroy(screen_t *s)
{
    formfill_t *x = (formfill_t *)s;
    wform_free(&x->f);
    free(x->vis);
    free(x);
}

static screen_t *formfill_new(const char *path)
{
    char root[ZL_PATH], err[256];
    forms_dir(root, sizeof root);
    formfill_t *x = xcalloc(1, sizeof *x);
    if (wform_load(path, root, &x->f, err, sizeof err)) {
        free(x);
        ui_message(err, "Form");
        return NULL;
    }
    wform_prefill(&x->f, clk_time());
    x->vis = xcalloc((size_t)(x->f.n + 1), sizeof *x->vis);
    for (int i = 0; i < x->f.n; i++)
        if (!x->f.f[i].hidden) x->vis[x->nvis++] = i;
    screen_init(&x->s, x->f.title, HINT_FORM);
    x->s.draw = formfill_draw;
    x->s.key = formfill_key;
    x->s.destroy = formfill_destroy;
    if (x->f.scripted)
        ui_notify("This form writes its message with a web browser's script: fill in its fields here");
    else if (!x->nvis)
        ui_notify("Nothing to fill in: p shows the message");
    return &x->s;
}

/* ---- browsing and finding forms ------------------------------------ */

typedef struct {
    screen_t s;
    listpos_t p;
    char dir[ZL_PATH];
    strv folders, forms; /* forms: names, or relative paths when found */
    int found;
} browse_t;

static void browse_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    browse_t *x = (browse_t *)s;
    int n = x->folders.n + x->forms.n;
    if (!n) {
        put(w, 0, 0, x->found ? "No form has that in its name." : "No forms here.", A(C_DIM, 0), wd);
        return;
    }
    list_fix(&x->p, n, h);
    char label[512];
    for (int r = 0; r < h && x->p.top + r < n; r++) {
        int i = x->p.top + r;
        if (i < x->folders.n) {
            snprintf(label, sizeof label, "%s/", x->folders.v[i]);
        } else {
            const char *name = x->forms.v[i - x->folders.n];
            size_t l = strlen(name);
            snprintf(label, sizeof label, "%.*s", (int)(l > 4 ? l - 4 : l), name); /* no .txt */
        }
        draw_row(w, r, 0, wd, label, NULL, 0, i == x->p.sel);
    }
}

static screen_t *browse_new(const char *dir, const char *title);

static int browse_key(screen_t *s, int k)
{
    browse_t *x = (browse_t *)s;
    int h, w, n = x->folders.n + x->forms.n;
    ui_main_size(&h, &w);
    if (list_nav(&x->p, n, k, h)) return 1;
    if (!key_enter(k) || !n) return 0;
    int i = x->p.sel;
    char p[ZL_PATH];
    if (i < x->folders.n) {
        path_join(p, sizeof p, x->dir, x->folders.v[i]);
        ui_push(browse_new(p, x->folders.v[i]));
    } else {
        path_join(p, sizeof p, x->dir, x->forms.v[i - x->folders.n]);
        screen_t *f = formfill_new(p);
        if (f) ui_push(f);
    }
    return 1;
}

static void browse_destroy(screen_t *s)
{
    browse_t *x = (browse_t *)s;
    sv_free(&x->folders);
    sv_free(&x->forms);
    free(x);
}

static browse_t *browse_alloc(const char *dir, const char *title)
{
    browse_t *x = xcalloc(1, sizeof *x);
    scopy(x->dir, sizeof x->dir, dir);
    sv_init(&x->folders);
    sv_init(&x->forms);
    screen_init(&x->s, title, "Enter:open esc:back");
    x->s.draw = browse_draw;
    x->s.key = browse_key;
    x->s.destroy = browse_destroy;
    return x;
}

static screen_t *browse_new(const char *dir, const char *title)
{
    browse_t *x = browse_alloc(dir, title);
    forms_list(dir, &x->folders, &x->forms);
    return &x->s;
}

static screen_t *search_new(const char *text)
{
    char root[ZL_PATH];
    forms_dir(root, sizeof root);
    browse_t *x = browse_alloc(root, "Forms found");
    x->found = 1;
    forms_search(root, text, &x->forms);
    return &x->s;
}

/* ---- requests ------------------------------------------------------ */

#define GRIB_GROUP "GRIB weather file (saildocs)"
#define QTH_LABEL "Position of a station"

typedef struct {
    screen_t s;
    listpos_t p;
    const char *group;
    int idx[256], n;
    int extra; /* a row after the catalog's: the QTH request */
} reqlist_t;

static void post_request(const char *label, const char *to, const char *subject, const char *body)
{
    char q[512], res[256];
    snprintf(q, sizeof q, "Post a request for \"%s\" to %s? It goes in the outbox: Connect sends it, and the reply "
                          "comes in on a later connect.",
             label, to);
    if (!ui_confirm(q, "Request")) return;
    if (post(to, "", subject, body, NULL, NULL, res, sizeof res) == 0) {
        zl_refresh();
        ui_notify("Request posted to the outbox");
    } else {
        ui_message(res, "Not posted");
    }
}

static void reqlist_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    reqlist_t *x = (reqlist_t *)s;
    int n = x->n + x->extra;
    list_fix(&x->p, n, h);
    for (int r = 0; r < h && x->p.top + r < n; r++) {
        int i = x->p.top + r;
        if (i < x->n) {
            const creq_t *c = &CATALOG[x->idx[i]];
            draw_row(w, r, 0, wd, c->label, ui_large() ? c->body : NULL, A(C_DIM, 0), i == x->p.sel);
        } else {
            draw_row(w, r, 0, wd, QTH_LABEL, ui_large() ? "QTH" : NULL, A(C_DIM, 0), i == x->p.sel);
        }
    }
}

static int reqlist_key(screen_t *s, int k)
{
    reqlist_t *x = (reqlist_t *)s;
    int h, w, n = x->n + x->extra;
    ui_main_size(&h, &w);
    if (list_nav(&x->p, n, k, h)) return 1;
    if (!key_enter(k) || !n) return 0;
    if (x->p.sel < x->n) {
        const creq_t *c = &CATALOG[x->idx[x->p.sel]];
        post_request(c->label, c->to, c->subject, c->body);
    } else { /* Winlink's QTH service: a station's last reported position */
        char *call = ui_prompt("Callsign", "", PROMPT_UPPER);
        if (call && *str_trim(call)) post_request(QTH_LABEL, "QTH", "POSITION REQUEST", str_trim(call));
        free(call);
    }
    return 1;
}

static screen_t *reqlist_new(const char *group)
{
    reqlist_t *x = xcalloc(1, sizeof *x);
    x->group = group;
    for (int i = 0; i < CATALOG_COUNT && x->n < 256; i++)
        if (!strcmp(CATALOG[i].group, group)) x->idx[x->n++] = i;
    x->extra = !strcmp(group, "Gateways & stations");
    screen_init(&x->s, group, "Enter:request esc:back");
    x->s.draw = reqlist_draw;
    x->s.key = reqlist_key;
    return &x->s;
}

static void grib_request_ask(void)
{
    const char *loc = cfg_str(&ZL.cfg, "station.locator", "");
    double la, lo;
    if (locator_to_latlon(loc, &la, &lo)) {
        ui_message("A GRIB file covers the area around your grid square. Set Grid in Settings first.",
                   "GRIB");
        return;
    }
    static const char *const sizes[] = {"2 x 2 degrees", "6 x 6 degrees", "10 x 10 degrees"};
    static const int half[] = {1, 3, 5};
    int c = ui_choose("Area around your grid square", sizes, 3, 1);
    if (c < 0) return;
    char *prod = ui_prompt("Data (WIND PRESS WAVES APCP PRMSL HGT500 SFCTMP TMP500 LFTX CAPE)", "WIND,PRESS",
                           PROMPT_UPPER);
    if (!prod) return;
    for (char *p = prod; *p; p++)
        if (*p == ' ') *p = ',';
    char *body = grib_request(loc, half[c], str_trim(prod));
    if (body) post_request("GRIB weather file", "query@saildocs.com", "REQUEST", body);
    free(body);
    free(prod);
}

/* ---- Forms & requests ---------------------------------------------- */

typedef struct {
    screen_t s;
    listpos_t p;
    const char *groups[16];
    int ngroups;
    char version[32];
} fr_t;

enum { FR_FORMS, FR_FIND, FR_UPDATE, FR_FIXED };

static int fr_rows(fr_t *x) { return FR_FIXED + x->ngroups + 1; } /* + GRIB */

static void fr_label(fr_t *x, int i, char *l, size_t n, char *r, size_t rn)
{
    *r = 0;
    if (i == FR_FORMS) {
        scopy(l, n, "Fill in a form");
        scopy(r, rn, *x->version ? x->version : "not downloaded");
    } else if (i == FR_FIND) {
        scopy(l, n, "Find a form by name");
    } else if (i == FR_UPDATE) {
        scopy(l, n, *x->version ? "Update the forms (internet)" : "Download the forms (internet)");
    } else if (i - FR_FIXED < x->ngroups) {
        snprintf(l, n, "Request: %s", x->groups[i - FR_FIXED]);
    } else {
        snprintf(l, n, "Request: %s", GRIB_GROUP);
    }
}

static void fr_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    fr_t *x = (fr_t *)s;
    int n = fr_rows(x);
    list_fix(&x->p, n, h);
    char l[96], r[48], row[112];
    for (int i = x->p.top; i < n && i - x->p.top < h; i++) {
        fr_label(x, i, l, sizeof l, r, sizeof r);
        if (i < 9) snprintf(row, sizeof row, "%d %s", i + 1, l);
        else snprintf(row, sizeof row, "  %s", l);
        draw_row(w, i - x->p.top, 0, wd, row, r, *x->version || i ? A(C_DIM, 0) : A(C_WARN, 0), i == x->p.sel);
    }
}

static void fr_show(screen_t *s)
{
    fr_t *x = (fr_t *)s;
    if (!forms_version(x->version, sizeof x->version)) *x->version = 0;
}

static int need_forms(fr_t *x)
{
    if (*x->version) return 1;
    ui_message("The Winlink forms aren't downloaded yet. Choose \"Download the forms\" while you have internet.",
               "Forms");
    return 0;
}

int forms_download(void)
{
    const char *pat = pat_binary();
    if (!pat) {
        ui_message("Pat is not installed (Setup & install).", "Forms");
        return 0;
    }
    ui_notify("Downloading the forms...");
    ui_redraw();
    char root[ZL_PATH], version[32];
    forms_dir(root, sizeof root);
    char *argv[] = {(char *)pat, "--forms", root, "templates", "update", NULL}, *out = NULL;
    int rc = run_capture(argv, NULL, &out, 180000);
    int ok = rc == 0 && forms_version(version, sizeof version);
    if (ok) {
        ui_notify("Forms %s ready", version);
    } else {
        char *t = out ? str_trim(out) : NULL;
        char *last = t ? strrchr(t, '\n') : NULL;
        ui_message(last ? last + 1 : t && *t ? t : "Pat couldn't download the forms.", "Forms not updated");
    }
    free(out);
    return ok;
}

static void update_forms(fr_t *x)
{
    if (!pat_binary()) {
        ui_message("Pat is not installed (Setup & install).", "Forms");
        return;
    }
    if (!ui_confirm("Download Winlink's standard forms with Pat? Needs internet.", "Forms")) return;
    forms_download();
    fr_show(&x->s);
}

static int fr_key(screen_t *s, int k)
{
    fr_t *x = (fr_t *)s;
    int h, w, n = fr_rows(x);
    ui_main_size(&h, &w);
    if (list_nav(&x->p, n, k, h)) return 1;
    int d = key_digit(k);
    if (d >= 0 && d < n) x->p.sel = d;
    if (!key_enter(k) && d < 0) return 0;
    int i = x->p.sel;
    char root[ZL_PATH];
    forms_dir(root, sizeof root);
    if (i == FR_FORMS) {
        if (need_forms(x)) ui_push(browse_new(root, "Forms"));
    } else if (i == FR_FIND) {
        if (!need_forms(x)) return 1;
        char *t = ui_prompt("Part of the form's name (e.g. 213, FEMA, radiogram)", "", 0);
        if (t && *str_trim(t)) ui_push(search_new(str_trim(t)));
        free(t);
    } else if (i == FR_UPDATE) {
        update_forms(x);
    } else if (i - FR_FIXED < x->ngroups) {
        ui_push(reqlist_new(x->groups[i - FR_FIXED]));
    } else {
        grib_request_ask();
    }
    return 1;
}

screen_t *forms_new(void)
{
    fr_t *x = xcalloc(1, sizeof *x);
    x->ngroups = catalog_groups(x->groups, 16);
    screen_init(&x->s, "Forms & requests", "Enter:open esc:back");
    x->s.draw = fr_draw;
    x->s.key = fr_key;
    x->s.show = fr_show;
    fr_show(&x->s);
    return &x->s;
}
