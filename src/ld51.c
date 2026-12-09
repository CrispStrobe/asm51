/*
 * ld51 - linker for the relocatable objects made by `asm51 -c`.
 *
 * Reads ASM51-OBJ objects and ar51 libraries, places segments by memory
 * space, resolves PUBLIC/EXTRN symbols, applies relocations and writes an
 * Intel HEX (and optionally binary) image, a map file and a symbol file.
 * The object and library formats are described in docs/object-format.md.
 *
 * SPDX-License-Identifier: MIT
 */
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LD51_VERSION "0.1.0"

enum { SP_CODE, SP_DATA, SP_IDATA, SP_BIT, SP_XDATA, NSPACE };
static const char *spname[] = { "CODE", "DATA", "IDATA", "BIT", "XDATA" };
enum { AL_UNIT, AL_PAGE, AL_INPAGE, AL_INBLOCK, AL_BITADDR };
static const char *alname[] = { "UNIT", "PAGE", "INPAGE", "INBLOCK", "BITADDRESSABLE" };
enum { R_ABS8, R_LO, R_HI, R_ABS16, R_A11 };
static const char *rname[] = { "ABS8", "LO", "HI", "ABS16", "A11" };

static int nerrors;

static void *xmalloc(size_t n)
{
	void *p = malloc(n ? n : 1);
	if (!p) {
		fprintf(stderr, "ld51: out of memory\n");
		exit(1);
	}
	return p;
}

static void *xrealloc(void *p, size_t n)
{
	p = realloc(p, n ? n : 1);
	if (!p) {
		fprintf(stderr, "ld51: out of memory\n");
		exit(1);
	}
	return p;
}

static char *xstrdup(const char *s)
{
	char *r = xmalloc(strlen(s) + 1);
	strcpy(r, s);
	return r;
}

static void err(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	fprintf(stderr, "ld51: error: ");
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
	va_end(ap);
	nerrors++;
}

static void die(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	fprintf(stderr, "ld51: ");
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
	va_end(ap);
	exit(1);
}

#define GROW(arr, n, cap)                                             \
	do {                                                          \
		if ((n) == (cap)) {                                   \
			(cap) = (cap) ? (cap) * 2 : 16;               \
			(arr) = xrealloc((arr), sizeof *(arr) * (cap)); \
		}                                                     \
	} while (0)

/* ------------------------------------------------------------ objects */

typedef struct Seg {
	char *name;
	int space, abs, align;
	long size;
	unsigned char *buf, *used; /* 64K, by offset (by address for ABS) */
	int group;                 /* relocatable: group index */
	long addr;                 /* relocatable: placed start of this part */
} Seg;

typedef struct Pub {
	char *name;
	int seg; /* -1: absolute */
	long val;
	char kind[8];
} Pub;

typedef struct Ext {
	int idx;
	char *name;
	int sym; /* resolved global symbol, -1 if none */
} Ext;

typedef struct Rel {
	int seg, type, tseg; /* tseg: segment index for 'S' */
	char tk;             /* 'A', 'S' or 'E' */
	int text;            /* index into exts for 'E' */
	long off, addend;
} Rel;

typedef struct Res {
	int seg;
	long lo, n;
} Res;

typedef struct Module {
	char *name, *file;
	int usingmask, linked;
	Seg *segs;
	int nsegs, csegs;
	Pub *pubs;
	int npubs, cpubs;
	Ext *exts;
	int nexts, cexts;
	Rel *rels;
	int nrels, crels;
	Res *res;
	int nres, cres;
} Module;

static Module *mods;
static int nmods, cmods;

static int space_of(const char *s)
{
	int i;
	for (i = 0; i < NSPACE; i++)
		if (!strcmp(s, spname[i]))
			return i;
	return -1;
}

static int align_of(const char *s)
{
	int i;
	for (i = 0; i < 5; i++)
		if (!strcmp(s, alname[i]))
			return i;
	return -1;
}

static int type_of(const char *s)
{
	int i;
	for (i = 0; i < 5; i++)
		if (!strcmp(s, rname[i]))
			return i;
	return -1;
}

static int hexval(int c)
{
	return isdigit(c) ? c - '0' : toupper(c) - 'A' + 10;
}

static Seg *mseg(Module *m, int i, const char *where)
{
	if (i < 0 || i >= m->nsegs)
		die("%s: bad segment index %d", where, i);
	return &m->segs[i];
}

/* parse one object held in text[0..len) */
static void parse_object(const char *text, size_t len, const char *file, int linked)
{
	Module *m;
	const char *p = text, *end = text + len;
	char line[8192], where[1100];
	int lno = 0, seen_end = 0;
	GROW(mods, nmods, cmods);
	m = &mods[nmods++];
	memset(m, 0, sizeof *m);
	m->file = xstrdup(file);
	m->linked = linked;
	m->name = xstrdup("?");
	while (p < end) {
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		size_t l = nl ? (size_t)(nl - p) : (size_t)(end - p);
		char a[256], b[256], c[256], d[256], e[256], f[256], g[256];
		int k, n;
		if (l >= sizeof line)
			die("%s: line %d too long", file, lno + 1);
		memcpy(line, p, l);
		line[l] = 0;
		if (l && line[l - 1] == '\r')
			line[l - 1] = 0;
		p = nl ? nl + 1 : end;
		lno++;
		snprintf(where, sizeof where, "%s:%d", file, lno);
		if (seen_end)
			die("%s: data after END", where);
		if (lno == 1) {
			if (strcmp(line, "ASM51-OBJ 1"))
				die("%s: not an asm51 object (expected 'ASM51-OBJ 1')", file);
			continue;
		}
		if (!line[0])
			continue;
		n = sscanf(line, "%255s %255s %255s %255s %255s %255s %255s", a, b, c, d, e, f, g);
		if (!strcmp(a, "MODULE") && n == 2) {
			free(m->name);
			m->name = xstrdup(b);
		} else if (!strcmp(a, "USING") && n == 2) {
			m->usingmask = (int)strtol(b, NULL, 16);
		} else if (!strcmp(a, "SEG") && n == 7) {
			Seg *s;
			if (atoi(b) != m->nsegs)
				die("%s: segments must be numbered in order", where);
			GROW(m->segs, m->nsegs, m->csegs);
			s = &m->segs[m->nsegs++];
			memset(s, 0, sizeof *s);
			s->name = xstrdup(c);
			s->space = space_of(d);
			s->abs = !strcmp(e, "ABS");
			s->size = strtol(f, NULL, 16);
			s->align = align_of(g);
			s->group = -1;
			if (s->space < 0 || s->align < 0 || (!s->abs && strcmp(e, "REL")) || s->size < 0 || s->size > 0x10000)
				die("%s: bad SEG record", where);
		} else if (!strcmp(a, "RES") && n == 4) {
			GROW(m->res, m->nres, m->cres);
			m->res[m->nres].seg = atoi(b);
			mseg(m, atoi(b), where);
			m->res[m->nres].lo = strtol(c, NULL, 16);
			m->res[m->nres].n = strtol(d, NULL, 16);
			if (m->res[m->nres].lo < 0 || m->res[m->nres].n < 0 || m->res[m->nres].lo + m->res[m->nres].n > 0x10000)
				die("%s: bad RES record", where);
			m->nres++;
		} else if (!strcmp(a, "DATA") && n == 4) {
			Seg *s = mseg(m, atoi(b), where);
			long o = strtol(c, NULL, 16);
			size_t dl = strlen(d);
			if (s->space != SP_CODE)
				die("%s: initialised data in a %s segment", where, spname[s->space]);
			if (!s->buf) {
				s->buf = xmalloc(65536);
				s->used = xmalloc(65536);
				memset(s->used, 0, 65536);
			}
			if (dl % 2 || o < 0 || o + (long)dl / 2 > 0x10000)
				die("%s: bad DATA record", where);
			for (k = 0; k < (int)dl / 2; k++) {
				if (!isxdigit((unsigned char)d[2 * k]) || !isxdigit((unsigned char)d[2 * k + 1]))
					die("%s: bad hex in DATA record", where);
				s->buf[o + k] = (unsigned char)(hexval(d[2 * k]) * 16 + hexval(d[2 * k + 1]));
				s->used[o + k] = 1;
			}
		} else if (!strcmp(a, "PUB") && n == 5) {
			Pub *u;
			GROW(m->pubs, m->npubs, m->cpubs);
			u = &m->pubs[m->npubs++];
			u->name = xstrdup(b);
			u->seg = atoi(c);
			if (u->seg >= 0)
				mseg(m, u->seg, where);
			u->val = strtol(d, NULL, 16);
			{
				size_t kl = strlen(e) < sizeof u->kind ? strlen(e) : sizeof u->kind - 1;
				memcpy(u->kind, e, kl);
				u->kind[kl] = 0;
			}
		} else if (!strcmp(a, "EXT") && n == 4) {
			Ext *x;
			GROW(m->exts, m->nexts, m->cexts);
			x = &m->exts[m->nexts++];
			x->idx = atoi(b);
			x->name = xstrdup(c);
			x->sym = -1;
		} else if (!strcmp(a, "REL") && n == 6) {
			Rel *r;
			GROW(m->rels, m->nrels, m->crels);
			r = &m->rels[m->nrels++];
			memset(r, 0, sizeof *r);
			r->seg = atoi(b);
			if (mseg(m, r->seg, where)->space != SP_CODE)
				die("%s: relocation in a %s segment", where, spname[m->segs[r->seg].space]);
			r->off = strtol(c, NULL, 16);
			r->type = type_of(d);
			r->tk = e[0];
			r->addend = strtol(f, NULL, 16);
			if (r->type < 0 || r->off < 0 || r->off > 0xFFFF || !strchr("ASE", r->tk) ||
			    (r->tk == 'A' && e[1]))
				die("%s: bad REL record", where);
			if (r->tk == 'S') {
				r->tseg = atoi(e + 1);
				mseg(m, r->tseg, where);
			} else if (r->tk == 'E') {
				int idx = atoi(e + 1);
				r->text = -1;
				for (k = 0; k < m->nexts; k++)
					if (m->exts[k].idx == idx)
						r->text = k;
				if (r->text < 0)
					die("%s: relocation refers to undeclared external %d", where, idx);
			}
		} else if (!strcmp(a, "END") && n == 1) {
			seen_end = 1;
		} else
			die("%s: bad record '%s'", where, line);
	}
	if (!seen_end)
		die("%s: truncated object (no END)", file);
}

static char *read_file(const char *file, size_t *len)
{
	FILE *f = fopen(file, "rb");
	char *buf = NULL;
	size_t n = 0, cap = 0, r;
	if (!f)
		die("cannot open %s", file);
	do {
		if (cap - n < 65536) {
			cap = cap ? cap * 2 : 131072;
			buf = xrealloc(buf, cap + 1);
		}
		r = fread(buf + n, 1, cap - n, f);
		n += r;
	} while (r);
	fclose(f);
	buf[n] = 0;
	*len = n;
	return buf;
}

#define AR_MAGIC "!<ar51>\n"

static void load(const char *file)
{
	size_t len;
	char *buf = read_file(file, &len);
	if (len >= strlen(AR_MAGIC) && !memcmp(buf, AR_MAGIC, strlen(AR_MAGIC))) {
		size_t pos = strlen(AR_MAGIC);
		while (pos < len) {
			char name[512], where[1100];
			long sz = 0;
			const char *nl = memchr(buf + pos, '\n', len - pos);
			if (!nl || sscanf(buf + pos, "MEMBER %511s %ld", name, &sz) != 2 || sz < 0 ||
			    (size_t)sz > len - (size_t)(nl + 1 - buf))
				die("%s: corrupt library", file);
			snprintf(where, sizeof where, "%s(%s)", file, name);
			pos = (size_t)(nl + 1 - buf);
			parse_object(buf + pos, (size_t)sz, where, 0);
			pos += (size_t)sz;
		}
	} else
		parse_object(buf, len, file, 1);
	free(buf);
}

/* ------------------------------------------------------------ symbols */

typedef struct Gsym {
	char *name;
	int mod, seg; /* mod -1: defined by the linker */
	long val;     /* final address once placed */
	const char *kind;
} Gsym;
static Gsym *gsyms;
static int ngsyms, cgsyms;

static int gfind(const char *name)
{
	int i;
	for (i = 0; i < ngsyms; i++)
		if (!strcmp(gsyms[i].name, name))
			return i;
	return -1;
}

static void add_pubs(int mi)
{
	Module *m = &mods[mi];
	int i;
	for (i = 0; i < m->npubs; i++) {
		Pub *u = &m->pubs[i];
		int g = gfind(u->name);
		if (g >= 0) {
			err("duplicate public symbol '%s' in %s (%s) and %s (%s)", u->name, mods[gsyms[g].mod].name,
			    mods[gsyms[g].mod].file, m->name, m->file);
			continue;
		}
		GROW(gsyms, ngsyms, cgsyms);
		gsyms[ngsyms].name = u->name;
		gsyms[ngsyms].mod = mi;
		gsyms[ngsyms].seg = u->seg;
		gsyms[ngsyms].val = u->val;
		gsyms[ngsyms].kind = u->kind;
		ngsyms++;
	}
}

/* pull library members that define still-undefined externals */
static void pull_members(void)
{
	int changed = 1;
	while (changed) {
		int mi, i, cand, j;
		changed = 0;
		for (mi = 0; mi < nmods; mi++) {
			if (!mods[mi].linked)
				continue;
			for (i = 0; i < mods[mi].nexts; i++) {
				const char *nm = mods[mi].exts[i].name;
				if (gfind(nm) >= 0)
					continue;
				for (cand = 0; cand < nmods; cand++) {
					if (mods[cand].linked)
						continue;
					for (j = 0; j < mods[cand].npubs; j++)
						if (!strcmp(mods[cand].pubs[j].name, nm))
							break;
					if (j < mods[cand].npubs) {
						mods[cand].linked = 1;
						add_pubs(cand);
						changed = 1;
						break;
					}
				}
			}
		}
	}
}

/* ---------------------------------------------------------- placement */

typedef struct Group {
	char *name;
	int space, align, fixed;
	long size, addr;
} Group;
static Group *groups;
static int ngroups, cgroups;

static unsigned char map_code[65536], map_xdata[65536], map_ram[256], map_bit[128];
static int owner[65536]; /* code byte writer: module + 1 */

static unsigned char *space_map(int sp, long *lim)
{
	switch (sp) {
	case SP_CODE: *lim = 0x10000; return map_code;
	case SP_XDATA: *lim = 0x10000; return map_xdata;
	case SP_BIT: *lim = 0x80; return map_bit;
	default: *lim = 0x100; return map_ram;
	}
}

static void mark(int sp, long lo, long n)
{
	long lim, a;
	unsigned char *map = space_map(sp, &lim);
	for (a = lo; a < lo + n && a < lim; a++) {
		map[a] = 1;
		if (sp == SP_BIT)
			map_ram[0x20 + a / 8] = 1;
	}
}

static int fits(const unsigned char *map, long a, long size, int align)
{
	long i;
	if (align == AL_PAGE && (a & 0xFF))
		return 0;
	if (align == AL_INPAGE && size && (a >> 8) != ((a + size - 1) >> 8))
		return 0;
	if (align == AL_INBLOCK && size && (a >> 11) != ((a + size - 1) >> 11))
		return 0;
	for (i = 0; i < size; i++)
		if (map[a + i])
			return 0;
	return 1;
}

static long first_fit(int sp, long lo, long hi, long size, int align)
{
	long lim, a;
	unsigned char *map = space_map(sp, &lim);
	if (hi > lim)
		hi = lim;
	for (a = lo; a + size <= hi; a++)
		if (fits(map, a, size, align))
			return a;
	return -1;
}

typedef struct Fix {
	char *name;
	long addr;
} Fix;
static Fix *fixes;
static int nfixes, cfixes;

static long loc[NSPACE], lim[NSPACE];

static void place_group(Group *g)
{
	long a, lo = loc[g->space], hi = lim[g->space];
	int sp = g->space;
	if (g->space == SP_DATA && g->align == AL_BITADDR)
		lo = 0x20, hi = 0x30;
	else if (g->space == SP_DATA && hi > 0x80)
		hi = 0x80;
	if (g->fixed) {
		long l;
		unsigned char *map = space_map(sp, &l);
		a = g->addr;
		if (a < 0 || a + g->size > l)
			err("segment %s (%ld bytes) at 0x%04lX is outside the %s space", g->name, g->size, a, spname[sp]);
		else if (!fits(map, a, g->size, g->align))
			err("segment %s cannot be placed at 0x%04lX (overlap or alignment)", g->name, a);
	} else {
		a = first_fit(sp, lo, hi, g->size, g->align);
		if (a < 0) {
			err("segment %s (%ld %s) does not fit in %s 0x%04lX-0x%04lX", g->name, g->size,
			    sp == SP_BIT ? "bits" : "bytes", spname[sp], lo, hi - 1);
			a = 0;
		}
	}
	g->addr = a;
	mark(sp, a, g->size);
}

static void place_all(void)
{
	int mi, i, j, banks = 1;
	static const int order[] = { SP_BIT, SP_DATA, SP_IDATA, SP_XDATA, SP_CODE };
	/* absolute segments */
	for (mi = 0; mi < nmods; mi++) {
		Module *m = &mods[mi];
		if (!m->linked)
			continue;
		banks |= m->usingmask;
		for (i = 0; i < m->nres; i++)
			if (m->segs[m->res[i].seg].abs)
				mark(m->segs[m->res[i].seg].space, m->res[i].lo, m->res[i].n);
	}
	for (i = 0; i < 4; i++)
		if (banks & (1 << i))
			mark(SP_DATA, i * 8, 8);
	/* groups: relocatable segments of the same name and space, concatenated in link order */
	for (mi = 0; mi < nmods; mi++) {
		Module *m = &mods[mi];
		if (!m->linked)
			continue;
		for (i = 0; i < m->nsegs; i++) {
			Seg *s = &m->segs[i];
			Group *g = NULL;
			if (s->abs)
				continue;
			for (j = 0; j < ngroups; j++)
				if (!strcmp(groups[j].name, s->name)) {
					g = &groups[j];
					if (g->space != s->space)
						err("segment %s is %s in %s but %s elsewhere", s->name, spname[s->space], m->name,
						    spname[g->space]);
					break;
				}
			if (!g) {
				GROW(groups, ngroups, cgroups);
				g = &groups[ngroups++];
				memset(g, 0, sizeof *g);
				g->name = s->name;
				g->space = s->space;
			}
			if (s->align != AL_UNIT) {
				if (g->align == AL_UNIT)
					g->align = s->align;
				else if (g->align != s->align)
					err("segment %s is %s in %s but %s elsewhere", s->name, alname[s->align], m->name,
					    alname[g->align]);
			}
			if (s->align == AL_PAGE)
				g->size = (g->size + 0xFF) & ~0xFFL;
			s->group = (int)(g - groups);
			s->addr = g->size; /* offset in the group for now */
			g->size += s->size;
		}
	}
	for (i = 0; i < nfixes; i++) {
		for (j = 0; j < ngroups; j++)
			if (!strcmp(groups[j].name, fixes[i].name))
				break;
		if (j == ngroups) {
			err("--seg %s: no such relocatable segment", fixes[i].name);
			continue;
		}
		groups[j].fixed = 1;
		groups[j].addr = fixes[i].addr;
		place_group(&groups[j]);
	}
	for (i = 0; i < 5; i++) {
		for (j = 0; j < ngroups; j++)
			if (groups[j].space == order[i] && !groups[j].fixed && groups[j].align == AL_BITADDR)
				place_group(&groups[j]);
		for (j = 0; j < ngroups; j++)
			if (groups[j].space == order[i] && !groups[j].fixed && groups[j].align != AL_BITADDR)
				place_group(&groups[j]);
	}
	for (mi = 0; mi < nmods; mi++)
		for (i = 0; mods[mi].linked && i < mods[mi].nsegs; i++)
			if (!mods[mi].segs[i].abs)
				mods[mi].segs[i].addr += groups[mods[mi].segs[i].group].addr;
}

static long seg_base(const Module *m, int seg)
{
	return seg < 0 || m->segs[seg].abs ? 0 : m->segs[seg].addr;
}

static void linker_symbol(const char *name, long val)
{
	if (gfind(name) >= 0)
		return;
	GROW(gsyms, ngsyms, cgsyms);
	gsyms[ngsyms].name = xstrdup(name);
	gsyms[ngsyms].mod = -1;
	gsyms[ngsyms].seg = -1;
	gsyms[ngsyms].val = val;
	gsyms[ngsyms].kind = "NUMB";
	ngsyms++;
}

static void resolve(void)
{
	int i, mi;
	char nm[600];
	for (i = 0; i < ngsyms; i++)
		if (gsyms[i].mod >= 0)
			gsyms[i].val += seg_base(&mods[gsyms[i].mod], gsyms[i].seg);
	for (mi = 0; mi < nmods; mi++) {
		Module *m = &mods[mi];
		if (!m->linked)
			continue;
		for (i = 0; i < m->nexts; i++) {
			const char *xn = m->exts[i].name;
			int g;
			/* s_SEG / l_SEG: start and length of a relocatable segment */
			for (g = 0; g < ngroups && gfind(xn) < 0; g++) {
				snprintf(nm, sizeof nm, "s_%s", groups[g].name);
				if (!strcmp(nm, xn))
					linker_symbol(nm, groups[g].addr);
				snprintf(nm, sizeof nm, "l_%s", groups[g].name);
				if (!strcmp(nm, xn))
					linker_symbol(nm, groups[g].size);
			}
			m->exts[i].sym = gfind(xn);
			if (m->exts[i].sym < 0) {
				int r, used = 0;
				for (r = 0; r < m->nrels; r++)
					if (m->rels[r].tk == 'E' && m->rels[r].text == i)
						used = 1;
				if (used)
					err("undefined symbol '%s' (referenced in module %s, %s)", m->exts[i].name, m->name,
					    m->file);
			}
		}
	}
}

/* -------------------------------------------------------------- image */

static unsigned char img[65536];
static unsigned char used[65536];
static long img_hi = -1;

static void build_image(void)
{
	int mi, i;
	long o;
	for (mi = 0; mi < nmods; mi++) {
		Module *m = &mods[mi];
		if (!m->linked)
			continue;
		for (i = 0; i < m->nsegs; i++) {
			Seg *s = &m->segs[i];
			long base = s->abs ? 0 : s->addr;
			if (!s->used)
				continue;
			for (o = 0; o <= 0xFFFF; o++) {
				long a;
				if (!s->used[o])
					continue;
				a = base + o;
				if (a > 0xFFFF) {
					err("segment %s of %s extends beyond 64K", s->name, m->name);
					break;
				}
				if (used[a]) {
					err("code at 0x%04lX is written by both %s and %s", a, mods[owner[a] - 1].name, m->name);
					continue;
				}
				img[a] = s->buf[o];
				used[a] = 1;
				owner[a] = mi + 1;
				if (a > img_hi)
					img_hi = a;
			}
		}
	}
	for (mi = 0; mi < nmods; mi++) {
		Module *m = &mods[mi];
		if (!m->linked)
			continue;
		for (i = 0; i < m->nrels; i++) {
			Rel *r = &m->rels[i];
			Seg *s = &m->segs[r->seg];
			long site = (s->abs ? 0 : s->addr) + r->off, v;
			char what[600];
			if (r->tk == 'A') {
				v = r->addend;
				snprintf(what, sizeof what, "0x%lX", v);
			} else if (r->tk == 'S') {
				v = seg_base(m, r->tseg) + r->addend;
				if (r->addend)
					snprintf(what, sizeof what, "%s%+ld", m->segs[r->tseg].name, r->addend);
				else
					snprintf(what, sizeof what, "%s", m->segs[r->tseg].name);
			} else {
				Ext *x = &m->exts[r->text];
				if (x->sym < 0)
					continue;
				v = gsyms[x->sym].val + r->addend;
				if (r->addend)
					snprintf(what, sizeof what, "%s%+ld", x->name, r->addend);
				else
					snprintf(what, sizeof what, "%s", x->name);
			}
			if (site + (r->type == R_ABS16 || r->type == R_A11 ? 1 : 0) > 0xFFFF) {
				err("%s: relocation site 0x%lX beyond 64K", m->name, site);
				continue;
			}
			switch (r->type) {
			case R_ABS8:
				if (v < 0 || v > 0xFF)
					err("%s: value 0x%lX of %s does not fit in 8 bits (at 0x%04lX)", m->name, v, what, site);
				img[site] = (unsigned char)v;
				break;
			case R_LO: img[site] = (unsigned char)(v & 0xFF); break;
			case R_HI: img[site] = (unsigned char)((v >> 8) & 0xFF); break;
			case R_ABS16:
				if (v < 0 || v > 0xFFFF)
					err("%s: value 0x%lX of %s does not fit in 16 bits (at 0x%04lX)", m->name, v, what, site);
				img[site] = (unsigned char)((v >> 8) & 0xFF);
				img[site + 1] = (unsigned char)(v & 0xFF);
				break;
			case R_A11:
				if (v < 0 || v > 0xFFFF || (v & 0xF800) != ((site + 2) & 0xF800))
					err("%s: %s target %s = 0x%04lX is not in the same 2K page as 0x%04lX", m->name,
					    (img[site] & 0x10) ? "ACALL" : "AJMP", what, v & 0xFFFF, site + 2);
				img[site] = (unsigned char)((img[site] & 0x1F) | ((v >> 3) & 0xE0));
				img[site + 1] = (unsigned char)(v & 0xFF);
				break;
			}
		}
	}
}

/* ------------------------------------------------------------ outputs */

static void write_hex(FILE *f)
{
	long a = 0;
	while (a <= 0xFFFF) {
		int n = 0, sum, i;
		if (!used[a]) {
			a++;
			continue;
		}
		while (n < 16 && a + n <= 0xFFFF && used[a + n])
			n++;
		fprintf(f, ":%02X%04lX00", n, a);
		sum = n + (int)(a >> 8) + (int)(a & 0xFF);
		for (i = 0; i < n; i++) {
			fprintf(f, "%02X", img[a + i]);
			sum += img[a + i];
		}
		fprintf(f, "%02X\n", (-sum) & 0xFF);
		a += n;
	}
	fprintf(f, ":00000001FF\n");
}

static int gsym_name_cmp(const void *x, const void *y)
{
	return strcmp(((const Gsym *)x)->name, ((const Gsym *)y)->name);
}

static int gsym_addr_cmp(const void *x, const void *y)
{
	const Gsym *a = x, *b = y;
	if (a->val != b->val)
		return a->val < b->val ? -1 : 1;
	return strcmp(a->name, b->name);
}

static void write_symbols(FILE *f)
{
	int i;
	Gsym *v = xmalloc(sizeof *v * (size_t)(ngsyms ? ngsyms : 1));
	memcpy(v, gsyms, sizeof *v * (size_t)ngsyms);
	qsort(v, (size_t)ngsyms, sizeof *v, gsym_name_cmp);
	fprintf(f, "SYMBOL                           TYPE   VALUE\n");
	for (i = 0; i < ngsyms; i++)
		fprintf(f, "%-32s %-6s %04lX\n", v[i].name, v[i].kind, v[i].val & 0xFFFF);
	free(v);
}

static void write_map(FILE *f)
{
	int mi, i, sp;
	Gsym *v;
	fprintf(f, "ld51 %s link map\n\nMODULES\n", LD51_VERSION);
	for (mi = 0; mi < nmods; mi++)
		if (mods[mi].linked)
			fprintf(f, "  %-24s %s\n", mods[mi].name, mods[mi].file);
	fprintf(f, "\nSEGMENTS\n  %-6s %-6s %-6s %-6s %-24s %s\n", "SPACE", "START", "END", "SIZE", "SEGMENT", "MODULE");
	for (sp = 0; sp < NSPACE; sp++)
		for (mi = 0; mi < nmods; mi++) {
			Module *m = &mods[mi];
			if (!m->linked)
				continue;
			for (i = 0; i < m->nsegs; i++) {
				Seg *s = &m->segs[i];
				if (s->space != sp)
					continue;
				if (s->abs) {
					int r;
					for (r = 0; r < m->nres; r++)
						if (m->res[r].seg == i)
							fprintf(f, "  %-6s %04lX   %04lX   %04lX   %-24s %s (ABS)\n", spname[sp], m->res[r].lo,
							        m->res[r].lo + m->res[r].n - 1, m->res[r].n, s->name, m->name);
				} else if (s->size)
					fprintf(f, "  %-6s %04lX   %04lX   %04lX   %-24s %s%s%s\n", spname[sp], s->addr,
					        s->addr + s->size - 1, s->size, s->name, m->name, s->align ? " " : "",
					        s->align ? alname[s->align] : "");
			}
		}
	fprintf(f, "\nSYMBOLS BY ADDRESS\n");
	v = xmalloc(sizeof *v * (size_t)(ngsyms ? ngsyms : 1));
	memcpy(v, gsyms, sizeof *v * (size_t)ngsyms);
	qsort(v, (size_t)ngsyms, sizeof *v, gsym_addr_cmp);
	for (i = 0; i < ngsyms; i++)
		fprintf(f, "  %04lX  %-6s %-32s %s\n", v[i].val & 0xFFFF, v[i].kind, v[i].name,
		        v[i].mod >= 0 ? mods[v[i].mod].name : "(linker)");
	free(v);
	{
		long a, n = 0;
		for (a = 0; a <= 0xFFFF; a++)
			n += used[a];
		fprintf(f, "\nIMAGE\n  %ld code byte(s), highest address %04lX\n", n, img_hi < 0 ? 0 : img_hi);
	}
}

/* ---------------------------------------------------------------- main */

static void usage(FILE *f)
{
	fprintf(f,
	        "ld51 " LD51_VERSION " - linker for asm51 relocatable objects\n"
	        "usage: ld51 [options] object|library ...\n"
	        "  -o FILE          Intel HEX output (default: first object with .hex)\n"
	        "  -b FILE          also write a raw binary image\n"
	        "  -m FILE          write a link map\n"
	        "  -s FILE          write the symbol table\n"
	        "  -f BYTE          fill byte for gaps in the binary image (default 0xFF)\n"
	        "  -B ADDR          start address of the binary image (default 0)\n"
	        "  -n               do not write the HEX file\n"
	        "  --code-loc ADDR  first address for relocatable CODE (default 0)\n"
	        "  --code-size N    size of the CODE range (default up to 64K)\n"
	        "  --xdata-loc ADDR first address for XDATA (default 0)\n"
	        "  --xdata-size N   size of the XDATA range (default up to 64K)\n"
	        "  --data-loc ADDR  first address for DATA (default 0; DATA stays below 80h)\n"
	        "  --idata-loc ADDR first address for IDATA (default 0; up to FFh)\n"
	        "  --idata-size N   size of the IDATA range\n"
	        "  --bit-loc ADDR   first bit address for BIT segments (default 0)\n"
	        "  --seg NAME=ADDR  place relocatable segment NAME at ADDR\n"
	        "  -V               print the version\n");
}

static long num(const char *s, const char *opt)
{
	char *e;
	long v;
	size_t l = strlen(s);
	if (l > 1 && (s[l - 1] == 'h' || s[l - 1] == 'H'))
		v = strtol(s, &e, 16), e += (*e == 'h' || *e == 'H');
	else
		v = strtol(s, &e, 0);
	if (!*s || *e || v < 0 || v > 0x10000)
		die("bad number '%s' for %s", s, opt);
	return v;
}

static char *with_ext(const char *src, const char *ext)
{
	const char *dot = strrchr(src, '.'), *sl = strrchr(src, '/');
	size_t base = dot && (!sl || dot > sl) ? (size_t)(dot - src) : strlen(src);
	char *r = xmalloc(base + strlen(ext) + 1);
	memcpy(r, src, base);
	strcpy(r + base, ext);
	return r;
}

int main(int argc, char **argv)
{
	const char *hexf = NULL, *binf = NULL, *mapf = NULL, *symf = NULL, *first = NULL;
	long fill = 0xFF, binbase = 0, size[NSPACE];
	int nohex = 0, i, nin = 0;
	char *alloc_hex = NULL;
	for (i = 0; i < NSPACE; i++)
		loc[i] = 0, size[i] = -1;
	for (i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (a[0] != '-' || !a[1]) {
			load(a);
			if (!first)
				first = a;
			nin++;
			continue;
		}
		if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
			usage(stdout);
			return 0;
		}
		if (!strcmp(a, "-V") || !strcmp(a, "--version")) {
			printf("ld51 %s\n", LD51_VERSION);
			return 0;
		}
		if (!strcmp(a, "-n")) {
			nohex = 1;
			continue;
		}
		if (i + 1 >= argc) {
			fprintf(stderr, "ld51: %s needs an argument\n", a);
			return 2;
		}
		if (!strcmp(a, "-o")) hexf = argv[++i];
		else if (!strcmp(a, "-b")) binf = argv[++i];
		else if (!strcmp(a, "-m")) mapf = argv[++i];
		else if (!strcmp(a, "-s")) symf = argv[++i];
		else if (!strcmp(a, "-f")) fill = num(argv[++i], a) & 0xFF;
		else if (!strcmp(a, "-B")) binbase = num(argv[++i], a);
		else if (!strcmp(a, "--code-loc")) loc[SP_CODE] = num(argv[++i], a);
		else if (!strcmp(a, "--code-size")) size[SP_CODE] = num(argv[++i], a);
		else if (!strcmp(a, "--xdata-loc")) loc[SP_XDATA] = num(argv[++i], a);
		else if (!strcmp(a, "--xdata-size")) size[SP_XDATA] = num(argv[++i], a);
		else if (!strcmp(a, "--data-loc")) loc[SP_DATA] = num(argv[++i], a);
		else if (!strcmp(a, "--idata-loc")) loc[SP_IDATA] = num(argv[++i], a);
		else if (!strcmp(a, "--idata-size")) size[SP_IDATA] = num(argv[++i], a);
		else if (!strcmp(a, "--bit-loc")) loc[SP_BIT] = num(argv[++i], a);
		else if (!strcmp(a, "--seg")) {
			const char *v = argv[++i], *eq = strchr(v, '=');
			char nm[512];
			if (!eq || eq == v || (size_t)(eq - v) >= sizeof nm)
				die("--seg needs NAME=ADDR");
			snprintf(nm, sizeof nm, "%.*s", (int)(eq - v), v);
			GROW(fixes, nfixes, cfixes);
			fixes[nfixes].name = xstrdup(nm);
			fixes[nfixes].addr = num(eq + 1, "--seg");
			nfixes++;
		} else {
			fprintf(stderr, "ld51: unknown option %s\n", a);
			usage(stderr);
			return 2;
		}
	}
	if (!nin) {
		usage(stderr);
		return 2;
	}
	for (i = 0; i < NSPACE; i++) {
		long l;
		space_map(i, &l);
		lim[i] = size[i] < 0 ? l : loc[i] + size[i];
		if (loc[i] >= l && size[i] != 0)
			die("start address 0x%lX is outside the %s space", loc[i], spname[i]);
	}
	for (i = 0; i < nmods; i++)
		if (mods[i].linked)
			add_pubs(i);
	pull_members();
	place_all();
	resolve();
	build_image();
	if (nerrors) {
		fprintf(stderr, "ld51: %d error(s); no output written\n", nerrors);
		return 1;
	}
	if (!nohex) {
		FILE *f;
		if (!hexf)
			hexf = alloc_hex = with_ext(first, ".hex");
		if (!(f = fopen(hexf, "w")))
			die("cannot write %s", hexf);
		write_hex(f);
		fclose(f);
	}
	if (binf) {
		FILE *f = fopen(binf, "wb");
		long a;
		if (!f)
			die("cannot write %s", binf);
		for (a = binbase; a <= img_hi; a++)
			fputc(used[a] ? img[a] : (int)fill, f);
		fclose(f);
	}
	if (mapf) {
		FILE *f = fopen(mapf, "w");
		if (!f)
			die("cannot write %s", mapf);
		write_map(f);
		fclose(f);
	}
	if (symf) {
		FILE *f = fopen(symf, "w");
		if (!f)
			die("cannot write %s", symf);
		write_symbols(f);
		fclose(f);
	}
	free(alloc_hex);
	return 0;
}
