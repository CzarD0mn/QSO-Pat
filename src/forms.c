#define _GNU_SOURCE
#include "forms.h"

#include "gps.h"

#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "paths.h"

/* ---- where the forms are ------------------------------------------- */

/* Pat's own default (its --forms option): its data folder, wherever the
 * mailbox is. */
void forms_dir(char *out, size_t n)
{
    const char *x = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    if (x && *x == '/') snprintf(out, n, "%s/pat/Standard_Forms", x);
    else snprintf(out, n, "%s/.local/share/pat/Standard_Forms", home ? home : ".");
}

int forms_version(char *out, size_t n)
{
    char d[ZL_PATH], p[ZL_PATH];
    forms_dir(d, sizeof d);
    snprintf(p, sizeof p, "%s/Standard_Forms_Version.dat", d);
    char *t = read_file(p, NULL);
    size_t k = 0;
    for (char *c = t; c && *c && k + 1 < n; c++) /* "1.1.6\t.0" was once released */
        if (!isspace((unsigned char)*c)) out[k++] = *c;
    if (n) out[k < n ? k : n - 1] = 0;
    free(t);
    return k > 0;
}

static int cmp_ci(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }

static int is_template_name(const char *name)
{
    size_t l = strlen(name);
    return l > 4 && !strcasecmp(name + l - 4, ".txt") && strcasecmp(name, "Changelog.txt");
}

int forms_list(const char *dir, strv *folders, strv *forms)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e;
    char p[ZL_PATH];
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        path_join(p, sizeof p, dir, e->d_name);
        if (is_dir(p)) sv_push(folders, e->d_name);
        else if (is_template_name(e->d_name)) sv_push(forms, e->d_name);
    }
    closedir(d);
    if (folders->n) qsort(folders->v, (size_t)folders->n, sizeof *folders->v, cmp_ci);
    if (forms->n) qsort(forms->v, (size_t)forms->n, sizeof *forms->v, cmp_ci);
    return folders->n + forms->n;
}

static void search_in(const char *root, const char *rel, const char *text, strv *out, int depth)
{
    char dir[ZL_PATH];
    if (*rel) snprintf(dir, sizeof dir, "%s/%s", root, rel);
    else scopy(dir, sizeof dir, root);
    strv folders, forms;
    sv_init(&folders);
    sv_init(&forms);
    forms_list(dir, &folders, &forms);
    for (int i = 0; i < forms.n; i++)
        if (strcasestr(forms.v[i], text)) sv_take(out, *rel ? xasprintf("%s/%s", rel, forms.v[i]) : xstrdup(forms.v[i]));
    for (int i = 0; depth < 4 && i < folders.n; i++) {
        char *sub = *rel ? xasprintf("%s/%s", rel, folders.v[i]) : xstrdup(folders.v[i]);
        search_in(root, sub, text, out, depth + 1);
        free(sub);
    }
    sv_free(&folders);
    sv_free(&forms);
}

int forms_search(const char *dir, const char *text, strv *out)
{
    int before = out->n;
    search_in(dir, "", text, out, 0);
    return out->n - before;
}

/* ---- placeholders: <Tag>, <var name>, {Tag} -------------------------- */

typedef const char *(*lookup_fn)(void *ctx, const char *name, int is_var);

/* Case is ignored, and spaces inside the brackets, as Pat does. A lookup
 * that returns NULL leaves the placeholder as it is. */
static char *replace_tags(const char *s, char open, char close, lookup_fn fn, void *ctx)
{
    sbuf b;
    sb_init(&b);
    for (const char *p = s; *p;) {
        if (*p == open) {
            const char *q = p + 1;
            while (*q == ' ' || *q == '\t') q++;
            int is_var = 0;
            if (!strncasecmp(q, "var", 3) && (q[3] == ' ' || q[3] == '\t')) {
                is_var = 1;
                q += 3;
                while (*q == ' ' || *q == '\t') q++;
            }
            const char *ns = q;
            while (isalnum((unsigned char)*q) || *q == '_' || *q == '-') q++; /* <var DESC-DELIVERY> in a LA form */
            const char *ne = q;
            while (*q == ' ' || *q == '\t') q++;
            if (ne > ns && *q == close) {
                char *name = xstrndup(ns, (size_t)(ne - ns));
                const char *v = fn(ctx, name, is_var);
                free(name);
                if (v) {
                    sb_puts(&b, v);
                    p = q + 1;
                    continue;
                }
            }
        }
        sb_putc(&b, *p++);
    }
    return sb_steal(&b);
}

/* ---- reading a template --------------------------------------------- */

static int valid_utf8(const unsigned char *s)
{
    while (*s) {
        int n = *s < 0x80 ? 0 : (*s & 0xe0) == 0xc0 ? 1 : (*s & 0xf0) == 0xe0 ? 2 : (*s & 0xf8) == 0xf0 ? 3 : -1;
        if (n < 0) return 0;
        s++;
        for (int i = 0; i < n; i++, s++)
            if ((*s & 0xc0) != 0x80) return 0;
    }
    return 1;
}

/* A template as UTF-8 text, without a BOM or CRs (a few standard forms
 * are Windows-1252). */
static char *read_text(const char *path)
{
    char *t = read_file(path, NULL);
    if (!t) return NULL;
    if (!valid_utf8((unsigned char *)t)) {
        sbuf b;
        sb_init(&b);
        /* Windows-1252: 0x80-0x9f are curly quotes, dashes and the like */
        static const unsigned short cp1252[32] = {
            0x20ac, 0xfffd, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6, 0x2030, 0x0160,
            0x2039, 0x0152, 0xfffd, 0x017d, 0xfffd, 0xfffd, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022,
            0x2013, 0x2014, 0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0xfffd, 0x017e, 0x0178};
        for (unsigned char *c = (unsigned char *)t; *c; c++) {
            if (*c < 0x80) sb_putc(&b, (char)*c);
            else if (*c < 0xa0) {
                unsigned u = cp1252[*c - 0x80];
                if (u < 0x800) {
                    sb_putc(&b, (char)(0xc0 | (u >> 6)));
                    sb_putc(&b, (char)(0x80 | (u & 0x3f)));
                } else {
                    sb_putc(&b, (char)(0xe0 | (u >> 12)));
                    sb_putc(&b, (char)(0x80 | ((u >> 6) & 0x3f)));
                    sb_putc(&b, (char)(0x80 | (u & 0x3f)));
                }
            } else {
                sb_putc(&b, (char)(0xc0 | (*c >> 6)));
                sb_putc(&b, (char)(0x80 | (*c & 0x3f)));
            }
        }
        free(t);
        t = sb_steal(&b);
    }
    char *s = t, *d = t;
    if (!strncmp(s, "\xef\xbb\xbf", 3)) s += 3;
    for (; *s; s++)
        if (*s != '\r') *d++ = *s;
    *d = 0;
    return t;
}

/* A file named by a template (Form:, ReplyTemplate:), as Pat finds it:
 * beside the template, with .html/.0/.txt guessed, case ignored, or
 * anywhere under the forms folder. Returns a malloc'd path or NULL. */
static char *find_in(const char *dir, const char *name, int depth)
{
    DIR *d = opendir(dir);
    if (!d) return NULL;
    char *hit = NULL, p[ZL_PATH];
    static const char *const ext[] = {"", ".html", ".0", ".txt"};
    struct dirent *e;
    strv subs;
    sv_init(&subs);
    while (!hit && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        for (int i = 0; i < 4 && !hit; i++) {
            char want[512];
            snprintf(want, sizeof want, "%s%s", name, ext[i]);
            if (!strcasecmp(e->d_name, want)) {
                path_join(p, sizeof p, dir, e->d_name);
                if (is_file(p)) hit = xstrdup(p);
            }
        }
        if (!hit && depth > 0) {
            path_join(p, sizeof p, dir, e->d_name);
            if (is_dir(p)) sv_push(&subs, p);
        }
    }
    closedir(d);
    for (int i = 0; !hit && i < subs.n; i++) hit = find_in(subs.v[i], name, depth - 1);
    sv_free(&subs);
    return hit;
}

static char *resolve_ref(const char *tdir, const char *root, const char *ref)
{
    char name[512];
    scopy(name, sizeof name, ref);
    char *n = str_trim(name);
    if (!*n || strstr(n, "..") || strchr(n, '/')) return NULL;
    char *hit = find_in(tdir, n, 0);
    if (!hit && root) hit = find_in(root, n, 4);
    return hit;
}

static const char *basename_of(const char *p)
{
    const char *s = p ? strrchr(p, '/') : NULL;
    return s ? s + 1 : p ? p : "";
}

/* Pat fills these itself; Def: lines and the form's own logic set others. */
static int implicit_var(const char *name)
{
    static const char *const v[] = {"msgsender", "msgto", "msgcc", "msgsubject", "msgbody", "msgp2p",
                                    "msgisforward", "msgisacknowledgement", "msgseqnum", "msgisreply",
                                    "templateversion", "txtstr", NULL};
    for (int i = 0; v[i]; i++)
        if (!strcasecmp(name, v[i])) return 1;
    return 0;
}

typedef struct {
    strv names, labels; /* in order of first use */
    const char *line;   /* body line being read, for labels */
    const char *line_at;
} collect_t;

static void lower(char *s)
{
    for (; *s; s++) *s = (char)tolower((unsigned char)*s);
}

/* "inc_name" -> "Inc name", "ChannelName2" -> "Channel name 2". */
static char *humanize(const char *name)
{
    sbuf b;
    sb_init(&b);
    for (const char *c = name; *c; c++) {
        char prev = c > name ? c[-1] : 0;
        if (*c == '_') {
            sb_putc(&b, ' ');
            continue;
        }
        if (prev && prev != '_' &&
            ((islower((unsigned char)prev) && isupper((unsigned char)*c)) ||
             (isalpha((unsigned char)prev) && isdigit((unsigned char)*c))))
            sb_putc(&b, ' ');
        sb_putc(&b, b.len ? (char)tolower((unsigned char)*c) : (char)toupper((unsigned char)*c));
    }
    return sb_steal(&b);
}

/* The text before a field on its line, after the previous field:
 * "1. Incident Name: <var inc_name>" -> "1. Incident Name". */
static char *clean_label(const char *s, size_t n)
{
    char buf[256];
    snprintf(buf, sizeof buf, "%.*s", (int)(n < 255 ? n : 255), s);
    for (char *c = buf; (c = strstr(c, "\xc2\xa0"));) { /* no-break space */
        *c = ' ';
        memmove(c + 1, c + 2, strlen(c + 2) + 1);
    }
    char *b = buf;
    const char *bar = strrchr(b, '|'), *tagend = strrchr(b, '>');
    if (tagend && (!bar || tagend > bar)) bar = tagend; /* "Seq: <seqnum>  Tag:" -> "Tag" */
    if (bar) b = (char *)bar + 1;
    static const char *trim = " \t:|-=_.,[]{}*>"; /* keep "Message#" */
    while (*b && strchr(trim, *b)) b++;
    size_t l = strlen(b);
    while (l && strchr(trim, b[l - 1])) b[--l] = 0;
    if (l > 48) {
        b[48] = 0;
        l = 48;
    }
    int alpha = 0;
    for (char *c = b; *c; c++) alpha |= isalpha((unsigned char)*c);
    return alpha ? xstrdup(b) : xstrdup("");
}

static int find_name(const strv *a, const char *name)
{
    for (int i = 0; i < a->n; i++)
        if (!strcasecmp(a->v[i], name)) return i;
    return -1;
}

static const char *collect_var(void *ctx, const char *name, int is_var)
{
    if (!is_var) return NULL;
    collect_t *c = ctx;
    if (implicit_var(name) || find_name(&c->names, name) >= 0) return "";
    char *k = xstrdup(name);
    lower(k);
    sv_take(&c->names, k);
    sv_take(&c->labels, xstrdup(""));
    return "";
}

/* Labels from the body: each field's text before it on its line. */
static void body_labels(const char *body, collect_t *c)
{
    const char *line = body;
    while (*line) {
        const char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) : strlen(line);
        const char *after_prev = line;
        for (const char *p = line; p < line + len;) {
            if (*p != '<') {
                p++;
                continue;
            }
            const char *q = p + 1;
            while (*q == ' ' || *q == '\t') q++;
            if (strncasecmp(q, "var", 3) || (q[3] != ' ' && q[3] != '\t')) {
                p++;
                continue;
            }
            q += 3;
            while (*q == ' ' || *q == '\t') q++;
            const char *ns = q;
            while (isalnum((unsigned char)*q) || *q == '_' || *q == '-') q++;
            const char *ne = q;
            while (*q == ' ' || *q == '\t') q++;
            if (ne == ns || *q != '>') {
                p++;
                continue;
            }
            char name[128];
            snprintf(name, sizeof name, "%.*s", (int)(ne - ns), ns);
            int i = find_name(&c->names, name);
            if (i >= 0 && !*c->labels.v[i]) {
                free(c->labels.v[i]);
                c->labels.v[i] = clean_label(after_prev, (size_t)(p - after_prev));
            }
            after_prev = q + 1;
            p = q + 1;
        }
        line += len;
        if (*line == '\n') line++;
    }
}

/* ---- the HTML form: labels, defaults, choices ------------------------ */

typedef struct {
    char name[96], id[96], type[24];
    char *value, *title, *placeholder, *label;
    int textarea, select, invisible;
    strv options;
} hel_t;

/* An attribute of an HTML tag, reading the attributes in turn so a word
 * inside another attribute's quotes (onkeyup="this.value=...") never
 * counts. */
static char *attr(const char *tag, size_t tlen, const char *key)
{
    const char *end = tag + tlen, *p = tag + 1;
    while (p < end && !isspace((unsigned char)*p)) p++; /* the tag name */
    size_t kl = strlen(key);
    while (p < end) {
        while (p < end && (isspace((unsigned char)*p) || *p == '/')) p++;
        const char *ns = p;
        while (p < end && !isspace((unsigned char)*p) && *p != '=' && *p != '/') p++;
        size_t nl = (size_t)(p - ns);
        while (p < end && isspace((unsigned char)*p)) p++;
        const char *vs = NULL, *ve = NULL;
        if (p < end && *p == '=') {
            p++;
            while (p < end && isspace((unsigned char)*p)) p++;
            if (p < end && (*p == '"' || *p == '\'')) {
                char q = *p++;
                vs = p;
                while (p < end && *p != q) p++;
                ve = p;
                if (p < end) p++;
            } else {
                vs = p;
                while (p < end && !isspace((unsigned char)*p)) p++;
                ve = p;
            }
        }
        if (nl == kl && !strncasecmp(ns, key, kl)) return vs ? xstrndup(vs, (size_t)(ve - vs)) : xstrdup("");
        if (nl == 0 && p < end) p++;
    }
    return NULL;
}

/* Text without tags or entities worth keeping, trimmed. */
static char *strip_html(const char *s, size_t n)
{
    sbuf b;
    sb_init(&b);
    int in = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '<') in = 1;
        else if (s[i] == '>') in = 0;
        else if (!in) {
            if (!strncmp(s + i, "&nbsp;", 6)) {
                sb_putc(&b, ' ');
                i += 5;
            } else if (!strncmp(s + i, "&amp;", 5)) {
                sb_putc(&b, '&');
                i += 4;
            } else sb_putc(&b, (s[i] == '\n' || s[i] == '\t') ? ' ' : s[i]);
        }
    }
    char *t = sb_steal(&b);
    char *r = xstrdup(str_trim(t));
    free(t);
    return r;
}

/* The '>' that ends the tag at p, skipping quoted attribute values. */
static const char *tag_end(const char *p)
{
    char q = 0;
    for (; *p; p++) {
        if (q) {
            if (*p == q) q = 0;
        } else if (*p == '"' || *p == '\'') q = *p;
        else if (*p == '>') return p;
    }
    return NULL;
}

static int html_parse(const char *html, hel_t **out)
{
    int n = 0, cap = 0;
    hel_t *v = NULL;
    for (const char *p = html; (p = strchr(p, '<'));) {
        int ta = !strncasecmp(p, "<textarea", 9), sel = !strncasecmp(p, "<select", 7), in = !strncasecmp(p, "<input", 6);
        if (!ta && !sel && !in) {
            p++;
            continue;
        }
        const char *e = tag_end(p);
        if (!e) break;
        size_t tl = (size_t)(e - p);
        char *name = attr(p, tl, "name");
        if (!name || !*name) {
            free(name);
            p = e;
            continue;
        }
        if (n == cap) {
            cap = cap ? cap * 2 : 64;
            v = xrealloc(v, (size_t)cap * sizeof *v);
        }
        hel_t *h = &v[n++];
        memset(h, 0, sizeof *h);
        sv_init(&h->options);
        scopy(h->name, sizeof h->name, name);
        free(name);
        char *t = attr(p, tl, "id");
        scopy(h->id, sizeof h->id, t ? t : "");
        free(t);
        t = attr(p, tl, "type");
        scopy(h->type, sizeof h->type, t ? t : (ta ? "textarea" : sel ? "select" : "text"));
        free(t);
        h->title = attr(p, tl, "title");
        h->placeholder = attr(p, tl, "placeholder");
        char *style = attr(p, tl, "style");
        h->invisible = style && strcasestr(style, "display") && strcasestr(style, "none");
        free(style);
        h->textarea = ta;
        h->select = sel;
        if (ta) {
            const char *end = strcasestr(e, "</textarea");
            h->value = end ? xstrndup(e + 1, (size_t)(end - e - 1)) : xstrdup("");
        } else if (sel) {
            const char *end = strcasestr(e, "</select");
            for (const char *o = e; end && (o = strcasestr(o, "<option")) && o < end;) {
                const char *oe = tag_end(o);
                if (!oe) break;
                char *val = attr(o, (size_t)(oe - o), "value");
                const char *ce = strcasestr(oe, "</option");
                if (!ce || ce > end) ce = strchr(oe + 1, '<');
                char *text = strip_html(oe + 1, ce ? (size_t)(ce - oe - 1) : 0);
                sv_push(&h->options, val ? val : text);
                if (!h->value && (strcasestr(o, " selected") && strcasestr(o, " selected") < oe))
                    h->value = xstrdup(val ? val : text);
                free(val);
                free(text);
                o = oe;
            }
            if (!h->value) h->value = xstrdup("");
        } else {
            h->value = attr(p, tl, "value");
            if (!h->value) h->value = xstrdup("");
        }
        p = e;
    }
    /* <label for="id">text</label> */
    for (const char *p = html; (p = strcasestr(p, "<label"));) {
        const char *e = tag_end(p);
        if (!e) break;
        char *f = attr(p, (size_t)(e - p), "for");
        const char *ce = strcasestr(e, "</label");
        if (f && ce) {
            for (int i = 0; i < n; i++)
                if (!v[i].label && *v[i].id && !strcmp(v[i].id, f)) v[i].label = strip_html(e + 1, (size_t)(ce - e - 1));
        }
        free(f);
        p = e;
    }
    *out = v;
    return n;
}

static void html_free(hel_t *v, int n)
{
    for (int i = 0; i < n; i++) {
        free(v[i].value);
        free(v[i].title);
        free(v[i].placeholder);
        free(v[i].label);
        sv_free(&v[i].options);
    }
    free(v);
}

/* The form's own {Tag} defaults, e.g. value="{GridSquare}", are filled at
 * build time; until then they are blank. */
static const char *no_tags(void *ctx, const char *name, int is_var) { return ""; }

static void apply_html(wform_t *f, hel_t *h, int hn)
{
    for (int i = 0; i < f->n; i++) {
        ffield_t *x = &f->f[i];
        hel_t *radio = NULL;
        for (int j = 0; j < hn; j++) {
            if (strcasecmp(h[j].name, x->name)) continue;
            hel_t *e = &h[j];
            if (!strcasecmp(e->type, "radio")) { /* each button one choice */
                if (!radio) radio = e;
                sv_push(&x->options, e->value);
                continue;
            }
            if (!strcasecmp(e->type, "hidden") || e->invisible || !strcasecmp(e->type, "button") ||
                !strcasecmp(e->type, "submit") || !strcasecmp(e->type, "file"))
                x->hidden = 1;
            if (!strcasecmp(e->type, "checkbox") && !x->options.n) {
                sv_push(&x->options, "");
                sv_push(&x->options, *e->value ? e->value : "true");
            }
            if (e->textarea && !e->invisible) x->multiline = 1;
            if (e->select)
                for (int k = 0; k < e->options.n; k++) sv_push(&x->options, e->options.v[k]);
            if (!*x->value && *e->value && strcasecmp(e->type, "checkbox")) {
                free(x->value);
                x->value = replace_tags(e->value, '{', '}', no_tags, NULL);
            }
            if (!*x->label) {
                const char *l = e->label && *e->label ? e->label : e->title && *e->title ? e->title : NULL;
                if (l) {
                    free(x->label);
                    x->label = clean_label(l, strlen(l));
                }
            }
            break;
        }
        if (radio && !*x->label && radio->label) {
            free(x->label);
            x->label = clean_label(radio->label, strlen(radio->label));
        }
    }
}

int wform_load(const char *path, const char *forms_root, wform_t *f, char *err, size_t n)
{
    memset(f, 0, sizeof *f);
    char *t = read_text(path);
    if (!t) {
        snprintf(err, n, "can't read %s", path);
        return -1;
    }
    f->path = xstrdup(path);
    const char *bn = basename_of(path);
    size_t bl = strlen(bn);
    f->title = xstrndup(bn, bl > 4 && !strcasecmp(bn + bl - 4, ".txt") ? bl - 4 : bl);
    char tdir[ZL_PATH];
    scopy(tdir, sizeof tdir, path);
    char *sl = strrchr(tdir, '/');
    if (sl) *sl = 0;
    else scopy(tdir, sizeof tdir, ".");

    collect_t c;
    sv_init(&c.names);
    sv_init(&c.labels);
    strv defs;
    sv_init(&defs);
    sbuf body;
    sb_init(&body);
    int in_body = 0, is_template = 0;
    char *line = t;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        if (in_body) {
            sb_puts(&body, line);
            sb_putc(&body, '\n');
        } else {
            char *colon = strchr(line, ':');
            char key[32] = "";
            if (colon && colon - line < (long)sizeof key) {
                snprintf(key, sizeof key, "%.*s", (int)(colon - line), line);
                char *k = str_trim(key);
                memmove(key, k, strlen(k) + 1);
            }
            const char *val = colon ? colon + 1 : "";
            if (!strcasecmp(key, "Msg")) {
                in_body = is_template = 1;
                sb_puts(&body, val);
            } else if (!strcasecmp(key, "Form")) {
                is_template = 1;
                char a[512];
                scopy(a, sizeof a, val);
                char *comma = strchr(a, ',');
                if (comma) *comma = 0;
                f->input_form = resolve_ref(tdir, forms_root, a);
                if (comma) f->display_form = resolve_ref(tdir, forms_root, comma + 1);
            } else if (!strcasecmp(key, "ReplyTemplate")) {
                f->reply_template = resolve_ref(tdir, forms_root, val);
            } else if (!strcasecmp(key, "To")) {
                free(f->to);
                f->to = xstrdup(val);
            } else if (!strcasecmp(key, "Cc")) {
                free(f->cc);
                f->cc = xstrdup(val);
            } else if (!strcasecmp(key, "Subject") || !strcasecmp(key, "Subj")) {
                free(f->subject);
                f->subject = xstrdup(val);
            } else if (!strcasecmp(key, "Def") || !strcasecmp(key, "Define")) {
                sv_push(&defs, val);
            } else if (!strcasecmp(key, "SeqInc")) {
                long by = 1;
                char v[32];
                scopy(v, sizeof v, val);
                char *tv = str_trim(v);
                if (*tv && str_to_int(tv, &by)) by = 1;
                f->seqinc += (int)by;
            }
        }
        line = nl ? nl + 1 : NULL;
    }
    free(t);
    if (!is_template) {
        snprintf(err, n, "%s is not a form template", bn);
        sb_free(&body);
        sv_free(&defs);
        sv_free(&c.names);
        sv_free(&c.labels);
        wform_free(f);
        return -1;
    }
    f->body = sb_steal(&body);
    if (!f->to) f->to = xstrdup("");
    if (!f->cc) f->cc = xstrdup("");
    if (!f->subject) f->subject = xstrdup("");

    /* Fields: every <var> used, in the message's order (as on the paper
     * form), then those only in To:/Cc:/Subject:, except what Def: lines
     * and Pat set. */
    strv defined;
    sv_init(&defined);
    for (int i = 0; i < defs.n; i++) {
        char *eq = strchr(defs.v[i], '=');
        if (!eq) continue;
        char *k = xstrndup(defs.v[i], (size_t)(eq - defs.v[i]));
        char *tk = str_trim(k);
        lower(tk);
        sv_push(&defined, tk);
        free(k);
    }
    const char *parts[] = {f->body, f->subject, f->to, f->cc};
    for (int i = 0; i < 4; i++) free(replace_tags(parts[i], '<', '>', collect_var, &c));
    for (int i = 0; i < defs.n; i++) free(replace_tags(defs.v[i], '<', '>', collect_var, &c));
    body_labels(f->body, &c);

    f->f = xcalloc((size_t)(c.names.n + defs.n + 1), sizeof *f->f);
    for (int i = 0; i < c.names.n; i++) {
        if (find_name(&defined, c.names.v[i]) >= 0) continue;
        ffield_t *x = &f->f[f->n++];
        x->name = xstrdup(c.names.v[i]);
        x->label = xstrdup(c.labels.v[i]);
        x->value = xstrdup("");
        sv_init(&x->options);
    }
    /* Def: values are form values too (in the XML), set by the template. */
    for (int i = 0; i < defs.n; i++) {
        char *eq = strchr(defs.v[i], '=');
        if (!eq) continue;
        char *k = xstrndup(defs.v[i], (size_t)(eq - defs.v[i]));
        char *tk = str_trim(k);
        lower(tk);
        ffield_t *x = wform_field(f, tk);
        if (!x) {
            x = &f->f[f->n++];
            x->name = xstrdup(tk);
            sv_init(&x->options);
        } else free(x->value);
        free(x->label);
        x->label = xstrdup("");
        char v[1024];
        scopy(v, sizeof v, eq + 1);
        x->value = xstrdup(str_trim(v)); /* placeholders in it: filled at build */
        x->hidden = 2;                    /* 2: a Def: value */
        free(k);
    }
    sv_free(&defined);
    sv_free(&defs);
    sv_free(&c.names);
    sv_free(&c.labels);

    if (f->input_form) {
        char *html = read_text(f->input_form);
        if (html) {
            hel_t *h = NULL;
            int hn = html_parse(html, &h);
            apply_html(f, h, hn);
            html_free(h, hn);
            free(html);
        }
    }
    for (int i = 0; i < f->n; i++) {
        ffield_t *x = &f->f[i];
        if (!x->label) x->label = xstrdup("");
        if (!*x->label) {
            free(x->label);
            x->label = humanize(x->name);
        }
        /* The exercise banner is set by a checkbox in the HTML. */
        if (!strcmp(x->name, "isexercise") && x->hidden == 1) {
            x->hidden = 0;
            sv_clear(&x->options);
            sv_push(&x->options, "");
            sv_push(&x->options, "** THIS IS AN EXERCISE **");
            free(x->label);
            x->label = xstrdup("Exercise");
        }
        if (!strcmp(x->name, "themsgsender")) x->hidden = 1; /* the sender's call */
    }
    /* A Radiogram or USGS "Did you feel it" form builds its whole message
     * with the browser's script: show its fields to fill in instead. */
    if (wform_visible(f) <= 2) {
        int shown = 0;
        for (int i = 0; i < f->n; i++)
            if (f->f[i].hidden == 1 && strcmp(f->f[i].name, "themsgsender")) {
                f->f[i].hidden = 0;
                shown++;
            }
        f->scripted = shown > 0;
    }
    return 0;
}

void wform_free(wform_t *f)
{
    for (int i = 0; i < f->n; i++) {
        free(f->f[i].name);
        free(f->f[i].label);
        free(f->f[i].value);
        sv_free(&f->f[i].options);
    }
    free(f->f);
    free(f->path);
    free(f->title);
    free(f->input_form);
    free(f->display_form);
    free(f->reply_template);
    free(f->to);
    free(f->cc);
    free(f->subject);
    free(f->body);
    memset(f, 0, sizeof *f);
}

ffield_t *wform_field(wform_t *f, const char *name)
{
    for (int i = 0; i < f->n; i++)
        if (!strcasecmp(f->f[i].name, name)) return &f->f[i];
    return NULL;
}

int wform_visible(const wform_t *f)
{
    int k = 0;
    for (int i = 0; i < f->n; i++) k += !f->f[i].hidden;
    return k;
}

void wform_prefill(wform_t *f, time_t now)
{
    struct tm tm;
    localtime_r(&now, &tm);
    char d[16], t[8];
    strftime(d, sizeof d, "%Y-%m-%d", &tm);
    strftime(t, sizeof t, "%H:%M", &tm);
    for (int i = 0; i < f->n; i++) {
        ffield_t *x = &f->f[i];
        if (*x->value || x->hidden) continue;
        if (!strcmp(x->name, "mdate") || !strcmp(x->name, "date")) {
            free(x->value);
            x->value = xstrdup(d);
        } else if (!strcmp(x->name, "mtime") || !strcmp(x->name, "time")) {
            free(x->value);
            x->value = xstrdup(t);
        }
    }
}

/* ---- building the message ------------------------------------------- */

typedef struct {
    wform_t *f;
    const wform_ctx_t *c;
    char tags[40][2][64]; /* name, value */
    int ntags;
    const char *to, *cc;
} build_t;

static void tag(build_t *b, const char *name, const char *value)
{
    if (b->ntags >= (int)(sizeof b->tags / sizeof *b->tags)) {
        fprintf(stderr, "forms: too many insertion tags\n"); /* the table is too small: a bug */
        return;
    }
    scopy(b->tags[b->ntags][0], 64, name);
    scopy(b->tags[b->ntags][1], 64, value ? value : "");
    b->ntags++;
}

static const char *lookup_tag(void *ctx, const char *name, int is_var)
{
    build_t *b = ctx;
    if (is_var) return NULL;
    for (int i = 0; i < b->ntags; i++)
        if (!strcasecmp(b->tags[i][0], name)) return b->tags[i][1];
    if (!strcasecmp(name, "MsgTo")) return b->to ? b->to : "";
    if (!strcasecmp(name, "MsgCc")) return b->cc ? b->cc : "";
    return NULL;
}

static const char *lookup_var(void *ctx, const char *name, int is_var)
{
    build_t *b = ctx;
    if (!is_var) return NULL;
    ffield_t *x = wform_field(b->f, name);
    if (x) return x->value;
    if (!strcasecmp(name, "msgsender")) return b->c->call;
    if (!strcasecmp(name, "templateversion")) return b->c->forms_version;
    if (!strcasecmp(name, "msgisreply") || !strcasecmp(name, "msgisforward") ||
        !strcasecmp(name, "msgisacknowledgement"))
        return "False";
    if (!strcasecmp(name, "msgseqnum")) return "0";
    return "";
}

static char *fill(build_t *b, const char *s)
{
    char *t = replace_tags(s, '<', '>', lookup_tag, b);
    char *v = replace_tags(t, '<', '>', lookup_var, b);
    free(t);
    return v;
}

static char *trimmed(const char *s)
{
    char *c = xstrdup(s);
    char *t = xstrdup(str_trim(c));
    free(c);
    return t;
}

/* Go's xml.EscapeText, so the XML matches Pat's byte for byte. */
static void xml_escape(sbuf *b, const char *s)
{
    for (; *s; s++) {
        switch (*s) {
        case '"': sb_puts(b, "&#34;"); break;
        case '\'': sb_puts(b, "&#39;"); break;
        case '&': sb_puts(b, "&amp;"); break;
        case '<': sb_puts(b, "&lt;"); break;
        case '>': sb_puts(b, "&gt;"); break;
        case '\t': sb_puts(b, "&#x9;"); break;
        case '\n': sb_puts(b, "&#xA;"); break;
        case '\r': sb_puts(b, "&#xD;"); break;
        default: sb_putc(b, *s);
        }
    }
}

static void xml_elem(sbuf *b, int indent, const char *name, const char *value)
{
    for (int i = 0; i < indent; i++) sb_puts(b, "    ");
    sb_printf(b, "<%s>", name);
    xml_escape(b, value);
    sb_printf(b, "</%s>\n", name);
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static char *build_xml(wform_t *f, const wform_ctx_t *c, strv *names, strv *values)
{
    sbuf b;
    sb_init(&b);
    char when[16];
    struct tm tm;
    gmtime_r(&c->now, &tm);
    strftime(when, sizeof when, "%Y%m%d%H%M%S", &tm);
    sb_puts(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<RMS_Express_Form>\n    <form_parameters>\n");
    xml_elem(&b, 2, "xml_file_version", "1.0");
    xml_elem(&b, 2, "rms_express_version", c->program);
    xml_elem(&b, 2, "submission_datetime", when);
    xml_elem(&b, 2, "senders_callsign", c->call);
    xml_elem(&b, 2, "grid_square", c->grid ? c->grid : "");
    xml_elem(&b, 2, "display_form", basename_of(f->display_form));
    xml_elem(&b, 2, "reply_template", f->reply_template ? basename_of(f->reply_template) : "");
    sb_puts(&b, "    </form_parameters>\n    <variables>\n");
    /* sorted by name, as Pat does */
    int n = names->n;
    int *idx = xcalloc((size_t)(n ? n : 1), sizeof *idx);
    char **keys = xcalloc((size_t)(n ? n : 1), sizeof *keys);
    for (int i = 0; i < n; i++) keys[i] = names->v[i];
    qsort(keys, (size_t)n, sizeof *keys, cmp_str);
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++)
            if (names->v[j] == keys[i]) idx[i] = j;
        char *v = trimmed(values->v[idx[i]]);
        xml_elem(&b, 2, keys[i], v);
        free(v);
    }
    free(idx);
    free(keys);
    sb_puts(&b, "    </variables>\n</RMS_Express_Form>");
    return sb_steal(&b);
}

void wform_build(wform_t *f, const wform_ctx_t *c, wform_msg_t *m)
{
    memset(m, 0, sizeof *m);
    sv_init(&m->att_names);
    sv_init(&m->att_data);
    build_t b = {.f = f, .c = c};
    struct tm lt, ut;
    localtime_r(&c->now, &lt);
    gmtime_r(&c->now, &ut);
    char s[64];
    tag(&b, "MsgSender", c->call);
    tag(&b, "Callsign", c->call);
    tag(&b, "ProgramVersion", c->program);
    strftime(s, sizeof s, "%Y-%m-%d %H:%M:%S", &lt), tag(&b, "DateTime", s);
    strftime(s, sizeof s, "%Y-%m-%d %H:%M:%SZ", &ut), tag(&b, "UDateTime", s);
    strftime(s, sizeof s, "%Y-%m-%d", &lt), tag(&b, "Date", s);
    strftime(s, sizeof s, "%Y-%m-%dZ", &ut), tag(&b, "UDate", s);
    strftime(s, sizeof s, "%H:%M:%S", &lt), tag(&b, "Time", s);
    strftime(s, sizeof s, "%H:%M:%SZ", &ut), tag(&b, "UTime", s);
    strftime(s, sizeof s, "%d%H%MZ %b %Y", &ut);
    str_upper(s);
    tag(&b, "UDTG", s);
    strftime(s, sizeof s, "%A", &lt), tag(&b, "Day", s);
    strftime(s, sizeof s, "%A", &ut), tag(&b, "UDay", s);
    tag(&b, "GridSquare", c->grid);
    /* the GPS tags as Pat makes them from gpsd */
    tag(&b, "GPSValid", c->has_pos ? "YES" : "NO");
    if (c->has_pos) {
        gps_format(2, c->lat, c->lon, s, sizeof s), tag(&b, "GPS", s);
        gps_format(1, c->lat, c->lon, s, sizeof s), tag(&b, "GPS_DECIMAL", s);
        gps_format(0, c->lat, c->lon, s, sizeof s), tag(&b, "GPS_SIGNED_DECIMAL", s);
        snprintf(s, sizeof s, "%.4f", c->lat), tag(&b, "Latitude", s), tag(&b, "GPSLatitude", s);
        snprintf(s, sizeof s, "%.4f", c->lon), tag(&b, "Longitude", s), tag(&b, "GPSLongitude", s);
    } else {
        static const char *const gps[] = {"GPS", "GPS_DECIMAL", "GPS_SIGNED_DECIMAL", "Latitude", "Longitude",
                                          "GPSLatitude", "GPSLongitude", NULL};
        for (int i = 0; gps[i]; i++) tag(&b, gps[i], "");
    }
    tag(&b, "InternetAvailable", "NO");
    tag(&b, "MsgIsReply", "False");
    tag(&b, "MsgIsForward", "False");
    tag(&b, "MsgIsAcknowledgement", "False");
    snprintf(s, sizeof s, "%03ld", c->seq), tag(&b, "SeqNum", s);

    /* Values the form computes from tags ({GridSquare}), Def: values, and
     * the sender. */
    for (int i = 0; i < f->n; i++) {
        ffield_t *x = &f->f[i];
        if (!strcmp(x->name, "themsgsender") && !*x->value) {
            free(x->value);
            x->value = xstrdup(c->call);
        }
    }
    for (int i = 0; i < f->n; i++) {
        ffield_t *x = &f->f[i];
        char *v = replace_tags(x->value, '{', '}', lookup_tag, &b);
        if (x->hidden == 2) {
            char *w = fill(&b, v);
            free(v);
            v = w;
        }
        free(x->value);
        x->value = v;
    }
    char *to = fill(&b, f->to), *cc = fill(&b, f->cc);
    m->to = trimmed(to);
    m->cc = trimmed(cc);
    free(to);
    free(cc);
    b.to = m->to;
    b.cc = m->cc;
    char *subj = fill(&b, f->subject);
    m->subject = trimmed(subj);
    free(subj);
    m->body = fill(&b, f->body);

    /* The form values Pat posts: its defaults, then the fields. */
    strv names, values;
    sv_init(&names);
    sv_init(&values);
    static const char *const def[][2] = {{"msgto", ""}, {"msgcc", ""}, {"msgsubject", ""}, {"msgbody", ""},
                                         {"msgp2p", ""}, {"txtstr", ""}, {"msgisforward", "False"},
                                         {"msgisacknowledgement", "False"}, {"msgseqnum", "0"},
                                         {"msgisreply", "False"}};
    sv_push(&names, "msgsender");
    sv_push(&values, c->call);
    sv_push(&names, "templateversion");
    sv_push(&values, c->forms_version);
    for (size_t i = 0; i < sizeof def / sizeof *def; i++) {
        if (wform_field(f, def[i][0])) continue;
        sv_push(&names, def[i][0]);
        sv_push(&values, def[i][1]);
    }
    if (!wform_field(f, "subjectline")) {
        sv_push(&names, "subjectline");
        sv_push(&values, "");
    }
    for (int i = 0; i < f->n; i++) {
        int k = find_name(&names, f->f[i].name);
        if (k >= 0) {
            free(values.v[k]);
            values.v[k] = xstrdup(f->f[i].value);
        } else {
            sv_push(&names, f->f[i].name);
            sv_push(&values, f->f[i].value);
        }
    }
    /* attached_textN + attached_fileN: a text attachment, not XML values */
    for (int i = 0; i < names.n;) {
        if (strncmp(names.v[i], "attached_text", 13)) {
            i++;
            continue;
        }
        char fk[64];
        snprintf(fk, sizeof fk, "attached_file%s", names.v[i] + 13);
        int fi = find_name(&names, fk);
        char *text = trimmed(values.v[i]);
        if (*text) {
            char *fname = fi >= 0 ? trimmed(values.v[fi]) : xstrdup("");
            sv_push(&m->att_names, *fname ? fname : "FormData.txt");
            sv_push(&m->att_data, values.v[i]);
            free(fname);
            int lo = i < fi ? i : fi, hi = i < fi ? fi : i;
            if (fi >= 0) {
                free(names.v[hi]);
                free(values.v[hi]);
                memmove(&names.v[hi], &names.v[hi + 1], (size_t)(names.n - hi) * sizeof *names.v);
                memmove(&values.v[hi], &values.v[hi + 1], (size_t)(values.n - hi) * sizeof *values.v);
                names.n--;
                values.n--;
            }
            free(names.v[lo]);
            free(values.v[lo]);
            memmove(&names.v[lo], &names.v[lo + 1], (size_t)(names.n - lo) * sizeof *names.v);
            memmove(&values.v[lo], &values.v[lo + 1], (size_t)(values.n - lo) * sizeof *values.v);
            names.n--;
            values.n--;
            i = lo;
        } else i++;
        free(text);
    }
    if (f->display_form) {
        char dn[256];
        const char *base = basename_of(f->display_form);
        const char *dot = strrchr(base, '.');
        snprintf(dn, sizeof dn, "RMS_Express_Form_%.*s.xml", (int)(dot ? dot - base : (long)strlen(base)), base);
        sv_push(&m->att_names, strlen(dn) > 255 ? dn + 17 : dn);
        sv_take(&m->att_data, build_xml(f, c, &names, &values));
    }
    sv_free(&names);
    sv_free(&values);
}

void wform_msg_free(wform_msg_t *m)
{
    free(m->to);
    free(m->cc);
    free(m->subject);
    free(m->body);
    sv_free(&m->att_names);
    sv_free(&m->att_data);
    memset(m, 0, sizeof *m);
}

/* ---- Pat's form sequence number --------------------------------------- */

static void seq_path(char *out, size_t n)
{
    const char *x = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
    if (x && *x) snprintf(out, n, "%s/pat/template-sequence-number.json", x);
    else snprintf(out, n, "%s/.local/state/pat/template-sequence-number.json", home ? home : ".");
}

long forms_seq_get(void)
{
    char p[ZL_PATH];
    seq_path(p, sizeof p);
    char *t = read_file(p, NULL);
    long v = 0;
    if (t) {
        char *s = str_trim(t);
        if (str_to_int(s, &v)) v = 0;
    }
    free(t);
    return v;
}

void forms_seq_add(long by)
{
    if (!by) return;
    char p[ZL_PATH];
    seq_path(p, sizeof p);
    char buf[32];
    int l = snprintf(buf, sizeof buf, "%ld\n", forms_seq_get() + by); /* JSON: a number */
    mkdirs_for(p, 0755);
    write_file_atomic(p, buf, (size_t)l, 0644);
}

/* ---- catalog requests -------------------------------------------------
 * Codes as KM4ACK's Pat Menu (patmenu2, GPL-3.0) posts them: a message to
 * INQUIRY with the subject REQUEST and catalog item codes in the body
 * (replies come on a later connect), or a saildocs command. */

#define INQ(g, l, code) {g, l, "INQUIRY", "REQUEST", code}
#define SAIL(g, l, cmd) {g, l, "query@saildocs.com", "REQUEST", cmd}

const creq_t CATALOG[] = {
    INQ("Propagation", "3-day propagation report", "PROP_3DAY"),
    INQ("Propagation", "Daily WWV report", "PROP_WWV"),

    INQ("Gateways & stations", "ARDOP gateway list", "PUB_ARDOP"),
    INQ("Gateways & stations", "Packet gateway list", "PUB_PACKET"),
    INQ("Gateways & stations", "Winlink stations near me", "WL2K_NEARBY"),
    INQ("Gateways & stations", "100 mobile stations", "WL2K_MOBILES"),

    INQ("Radar", "National (CONUS)", "US.RAD.CONUS"),
    INQ("Radar", "Pacific Northwest", "US.RAD.PNW"),
    INQ("Radar", "North Rockies", "US.RAD.NROC"),
    INQ("Radar", "Upper Mississippi Valley", "US.RAD.UMVAL"),
    INQ("Radar", "Central Great Lakes", "US.RAD.GRLAK"),
    INQ("Radar", "Northeast", "US.RAD.NEAST"),
    INQ("Radar", "Pacific Southwest", "US.RAD.PACSW"),
    INQ("Radar", "Southern Rockies", "US.RAD.SROC"),
    INQ("Radar", "Southern Plains", "US.RAD.SPLA"),
    INQ("Radar", "Southern Mississippi Valley", "US.RAD.SMVAL"),
    INQ("Radar", "Southeast", "US.RAD.SEAST"),
    INQ("Radar", "Alaska", "US.RAD.ALASK"),
    INQ("Radar", "Hawaii", "US.RAD.HAWAI"),
    INQ("Radar", "Guam", "US.RAD.GUAM"),
    INQ("Radar", "Puerto Rico", "US.RAD.PR"),

    INQ("Weather", "SOUTHCENTRAL AK", "FPAK61.PAFC"),
    INQ("Weather", "SW AK & ALEUTIAN ISLANDS", "FPAK62.PAFC"),
    INQ("Weather", "PR", "FPCA62.TJSJ"),
    INQ("Weather", "HI", "FPHW60.PHFO"),
    INQ("Weather", "ZONE FORECAST TN VALLEY", "FPUS54.KHUN"),
    INQ("Weather", "VA", "FPUS61.KAKQ"),
    INQ("Weather", "CT MA RI", "FPUS61.KBOX"),
    INQ("Weather", "VT", "FPUS61.KBTV"),
    INQ("Weather", "NY", "FPUS61.KBUF"),
    INQ("Weather", "ME", "FPUS61.KCAR"),
    INQ("Weather", "OH", "FPUS61.KCLE"),
    INQ("Weather", "PA", "FPUS61.KCTP"),
    INQ("Weather", "ME NH", "FPUS61.KGYX"),
    INQ("Weather", "MD PANHANDLE WV", "FPUS61.KLWX"),
    INQ("Weather", "NE NJ SE NY S CT", "FPUS61.KOKX"),
    INQ("Weather", "DE NJ", "FPUS61.KPHI"),
    INQ("Weather", "WV KY SE OH SE VA", "FPUS61.KRLX"),
    INQ("Weather", "SC", "FPUS62.KCAE"),
    INQ("Weather", "GA", "FPUS62.KFFC"),
    INQ("Weather", "NE FL SE GA", "FPUS62.KJAX"),
    INQ("Weather", "FL KEYS", "FPUS62.KKEY"),
    INQ("Weather", "FL", "FPUS62.KMFL"),
    INQ("Weather", "NC", "FPUS62.KRAH"),
    INQ("Weather", "TALLAHASSEE FL AREA", "FPUS62.KTAE"),
    INQ("Weather", "ND", "FPUS63.KBIS"),
    INQ("Weather", "IA", "FPUS63.KDMX"),
    INQ("Weather", "SD", "FPUS63.KFSD"),
    INQ("Weather", "MI", "FPUS63.KGRR"),
    INQ("Weather", "KS", "FPUS63.KICT"),
    INQ("Weather", "IL", "FPUS63.KILX"),
    INQ("Weather", "IN", "FPUS63.KIND"),
    INQ("Weather", "KY", "FPUS63.KLMK"),
    INQ("Weather", "MO", "FPUS63.KLSX"),
    INQ("Weather", "WI", "FPUS63.KMKX"),
    INQ("Weather", "MN", "FPUS63.KMPX"),
    INQ("Weather", "AL", "FPUS64.KBMX"),
    INQ("Weather", "DEEP SOUTH TEXAS", "FPUS64.KBRO"),
    INQ("Weather", "SOUTH TEXAS", "FPUS64.KCRP"),
    INQ("Weather", "SW SCENTRAL NM FAR WEST TEXAS", "FPUS64.KEPZ"),
    INQ("Weather", "SW SCENTRAL NM FAR WEST TEXAS", "FPUS64.KEWX"),
    INQ("Weather", "TX FORT WORTH NWS", "FPUS64.KFWD"),
    INQ("Weather", "SE TX", "FPUS64.KHGX"),
    INQ("Weather", "TAB ST TN VALLEY AND N AL", "FPUS64.KHUN"),
    INQ("Weather", "MS", "FPUS64.KJAN"),
    INQ("Weather", "LA", "FPUS64.KLIX"),
    INQ("Weather", "AR", "FPUS64.KLZK"),
    INQ("Weather", "TX MIDLAND NWS", "FPUS64.KMAF"),
    INQ("Weather", "MIDDLE TN", "FPUS64.KOHX"),
    INQ("Weather", "TX SAN ANGELO NWS", "FPUS64.KSJT"),
    INQ("Weather", "E OK & NW AR", "FPUS64.KTSA"),
    INQ("Weather", "N & CENTRAL NM", "FPUS65.KABQ"),
    INQ("Weather", "SW ID & SE OR", "FPUS65.KBOI"),
    INQ("Weather", "CO", "FPUS65.KBOU"),
    INQ("Weather", "S CENTRAL & SOUTHEASTERN MT", "FPUS65.KBYZ"),
    INQ("Weather", "WY", "FPUS65.KCYS"),
    INQ("Weather", "AZ", "FPUS65.KFGZ"),
    INQ("Weather", "NE MT", "FPUS65.KGGW"),
    INQ("Weather", "NORTHEN AND CENTRAL NV", "FPUS65.KLKN"),
    INQ("Weather", "SE ID", "FPUS65.KPIH"),
    INQ("Weather", "SW AZ & SE CA", "FPUS65.KPSR"),
    INQ("Weather", "NV", "FPUS65.KREV"),
    INQ("Weather", "UT", "FPUS65.KSLC"),
    INQ("Weather", "GREAT BASIN & MOJAVE", "FPUS65.KVEF"),
    INQ("Weather", "N AZ", "FPUS65.SFT"),
    INQ("Weather", "N CA", "FPUS66.KEKA"),
    INQ("Weather", "SOUTHERN CA", "FPUS66.KLOX"),
    INQ("Weather", "S OR & N CA", "FPUS66.KMFR"),
    INQ("Weather", "SAN FRANCISCO BAY AREA", "FPUS66.KMTR"),
    INQ("Weather", "E WA & N ID", "FPUS66.KOTX"),
    INQ("Weather", "NE OR & SE WA", "FPUS66.KPDT"),
    INQ("Weather", "OREGON TEXT FORCAST", "FPUS66.KPQR"),
    INQ("Weather", "NW WA", "FPUS66.KSEW"),
    INQ("Weather", "EXTREME SW CA", "FPUS66.KSGX"),
    INQ("Weather", "N & CENTRAL CA", "FPUS66.KSTO"),
    INQ("Weather", "CA", "FPUS66.KSTOA"),

    SAIL("News (saildocs)", "Reuters daily news", "send Reuters-Daily-News"),
    SAIL("News (saildocs)", "Reuters markets", "send Reuters-Market"),
    SAIL("News (saildocs)", "Reuters money", "send Reuters-Money"),
    SAIL("News (saildocs)", "Reuters US news", "send Reuters-US-News"),
};
const int CATALOG_COUNT = (int)(sizeof CATALOG / sizeof *CATALOG);

int catalog_groups(const char **out, int max)
{
    int n = 0;
    for (int i = 0; i < CATALOG_COUNT; i++) {
        int seen = 0;
        for (int j = 0; j < n; j++) seen |= !strcmp(out[j], CATALOG[i].group);
        if (!seen && n < max) out[n++] = CATALOG[i].group;
    }
    return n;
}

int locator_to_latlon(const char *loc, double *lat, double *lon)
{
    size_t l = strlen(loc);
    if (l != 4 && l != 6 && l != 8) return -1;
    int A = toupper((unsigned char)loc[0]) - 'A', B = toupper((unsigned char)loc[1]) - 'A';
    if (A < 0 || A > 17 || B < 0 || B > 17 || !isdigit((unsigned char)loc[2]) || !isdigit((unsigned char)loc[3]))
        return -1;
    double lo = -180 + A * 20 + (loc[2] - '0') * 2, la = -90 + B * 10 + (loc[3] - '0');
    double wlo = 2, wla = 1;
    if (l >= 6) {
        int c = tolower((unsigned char)loc[4]) - 'a', d = tolower((unsigned char)loc[5]) - 'a';
        if (c < 0 || c > 23 || d < 0 || d > 23) return -1;
        wlo = 2.0 / 24;
        wla = 1.0 / 24;
        lo += c * wlo;
        la += d * wla;
    }
    *lon = lo + wlo / 2;
    *lat = la + wla / 2;
    return 0;
}

char *grib_request(const char *locator, int half_deg, const char *products)
{
    double la, lo;
    if (locator_to_latlon(locator, &la, &lo)) return NULL;
    int s = (int)lround(la) - half_deg, n = (int)lround(la) + half_deg;
    int w = (int)lround(lo) - half_deg, e = (int)lround(lo) + half_deg;
    if (s < -90) s = -90;
    if (n > 90) n = 90;
    if (w < -180) w += 360;
    if (e > 180) e -= 360;
    return xasprintf("send gfs:%d%c,%d%c,%d%c,%d%c|2,2|24,48,72|%s", abs(s), s < 0 ? 'S' : 'N', abs(n),
                     n < 0 ? 'S' : 'N', abs(w), w < 0 ? 'W' : 'E', abs(e), e < 0 ? 'W' : 'E', products);
}
