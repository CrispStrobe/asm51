/*
 * asm51 - a small, clean-room two-pass assembler for the Intel 8051 family
 * (Intel ASM51 / Keil A51 dialect and an sdas8051-style subset). It writes
 * absolute images, or relocatable objects for ld51 with -c.
 *
 * Written from public instruction-set documentation only.
 * SPDX-License-Identifier: MIT
 */
#include <ctype.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ASM51_VERSION "0.2.0"
#define MAXLINE 2048
#define MAXARGS 64
#define MAXDEPTH 64

enum { D_AUTO, D_ASM51, D_SDAS };
static int dialect = D_AUTO;

/* ------------------------------------------------------------ utilities */

static void *xmalloc(size_t n)
{
	void *p = malloc(n ? n : 1);
	if (!p) {
		fprintf(stderr, "asm51: out of memory\n");
		exit(2);
	}
	return p;
}

static char *xstrdup(const char *s)
{
	size_t n = strlen(s) + 1;
	char *p = xmalloc(n);
	memcpy(p, s, n);
	return p;
}

static char *xstrndup(const char *s, size_t n)
{
	char *p = xmalloc(n + 1);
	memcpy(p, s, n);
	p[n] = 0;
	return p;
}

static int ieq(const char *a, const char *b)
{
	while (*a && *b) {
		if (toupper((unsigned char)*a) != toupper((unsigned char)*b))
			return 0;
		a++, b++;
	}
	return *a == *b;
}

static int strncasecmp_portable(const char *a, const char *b, size_t n)
{
	size_t i;
	for (i = 0; i < n; i++) {
		int x = toupper((unsigned char)a[i]), y = toupper((unsigned char)b[i]);
		if (x != y)
			return x - y;
		if (!x)
			return 0;
	}
	return 0;
}

static int is_id1(int c) { return isalpha(c) || c == '_' || c == '?'; }
static int is_idc(int c) { return isalnum(c) || c == '_' || c == '?'; }
static const char *skipws(const char *p)
{
	while (*p == ' ' || *p == '\t' || *p == '\f' || *p == '\v')
		p++;
	return p;
}

static void rtrim(char *s)
{
	size_t n = strlen(s);
	while (n && isspace((unsigned char)s[n - 1]))
		s[--n] = 0;
}

/* --------------------------------------------------------- diagnostics */

static const char *cur_file = "";
static int cur_line;
static char cur_ctx[256];
static int nerrors, nwarnings;
static int pass, final_pass;
static jmp_buf line_jb;
static int in_line;
static char line_errmsg[512];

static void vdiag(const char *kind, const char *fmt, va_list ap)
{
	char msg[400];
	vsnprintf(msg, sizeof msg, fmt, ap);
	fprintf(stderr, "%s:%d: %s: %s", cur_file, cur_line, kind, msg);
	if (cur_ctx[0])
		fprintf(stderr, " (%s)", cur_ctx);
	fputc('\n', stderr);
	snprintf(line_errmsg, sizeof line_errmsg, "*** %s: %s", kind, msg);
}

static void error(const char *fmt, ...)
{
	if (final_pass) {
		va_list ap;
		va_start(ap, fmt);
		vdiag("error", fmt, ap);
		va_end(ap);
		nerrors++;
	}
	if (in_line)
		longjmp(line_jb, 1);
}

/* report an error without abandoning the line (the line still takes its size) */
static void soft_error(const char *fmt, ...)
{
	if (final_pass) {
		va_list ap;
		va_start(ap, fmt);
		vdiag("error", fmt, ap);
		va_end(ap);
		nerrors++;
	}
}

static void warn(const char *fmt, ...)
{
	if (final_pass) {
		va_list ap;
		va_start(ap, fmt);
		vdiag("warning", fmt, ap);
		va_end(ap);
		nwarnings++;
	}
}

/* fatal structural errors are reported in any pass and stop assembly */
static void fatal(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vdiag("error", fmt, ap);
	va_end(ap);
	exit(1);
}

/* ------------------------------------------------------------- symbols */

enum { S_NUM, S_SET, S_CODE, S_DATA, S_IDATA, S_XDATA, S_BIT, S_LABEL };
static const char *kindname[] = { "NUMB", "NUMB", "CODE", "DATA", "IDATA", "XDATA", "BIT", "LABEL" };

typedef struct Sym {
	struct Sym *next;
	char *name;
	long val;
	int kind;
	int pass_def; /* pass in which it was last defined */
	int line;
	const char *file;
	int rb; /* relocation base: 0 absolute, 1..NAREA area+1, RB_EXT+i external i */
} Sym;

/* relocatable object mode (-c) */
static int objmode;
#define RB_EXT 1000
static int g_def_rb; /* relocation base given to the next define() */
static int g_rb, g_mod, g_relbad; /* tag of the last evaluated (sub)expression */
enum { MOD_NONE, MOD_LO, MOD_HI };

/* PUBLIC / EXTRN / .globl declarations (persist across passes) */
typedef struct Glob {
	char *name;
	int is_pub, is_ext, is_globl, kind;
	const char *file;
	int line;
} Glob;
static Glob *globs;
static int nglobs, cglobs;

#define HSIZE 2048
static Sym *symtab[HSIZE];
static Sym *predef[HSIZE];
static int predef_on;
static int changed;
static char changed_name[128];

static unsigned hash(const char *s)
{
	unsigned h = 5381;
	while (*s)
		h = h * 33 + (unsigned char)toupper((unsigned char)*s++);
	return h % HSIZE;
}

static int case_fold(void) { return dialect != D_SDAS; }

static Sym *find(Sym **tab, const char *name, int fold)
{
	Sym *s;
	for (s = tab[hash(name)]; s; s = s->next)
		if (fold ? ieq(s->name, name) : !strcmp(s->name, name))
			return s;
	return NULL;
}

static Sym *add(Sym **tab, const char *name)
{
	unsigned h = hash(name);
	Sym *s = xmalloc(sizeof *s);
	memset(s, 0, sizeof *s);
	s->name = xstrdup(name);
	s->next = tab[h];
	tab[h] = s;
	return s;
}

static void def_predef(const char *name, long val, int kind)
{
	Sym *s = find(predef, name, 1);
	if (!s)
		s = add(predef, name);
	s->val = val;
	s->kind = kind;
}

/* sdas local labels n$ are scoped between ordinary labels */
static int local_scope;

static const char *symkey(const char *name, char *buf, size_t n)
{
	size_t l = strlen(name);
	if (l > 1 && name[l - 1] == '$' && isdigit((unsigned char)name[0])) {
		snprintf(buf, n, "%s@%d", name, local_scope);
		return buf;
	}
	return name;
}

static int is_local_name(const char *name)
{
	size_t l = strlen(name);
	return l > 1 && name[l - 1] == '$' && isdigit((unsigned char)name[0]);
}

static void define(const char *name, long val, int kind)
{
	char kb[160];
	const char *key = symkey(name, kb, sizeof kb);
	Sym *s = find(symtab, key, case_fold());
	if (!s)
		s = add(symtab, key);
	if (s->pass_def == pass && !(s->kind == S_SET && kind == S_SET))
		error("symbol '%s' is already defined (at %s:%d)", name, s->file, s->line);
	if (s->pass_def != pass && s->pass_def > 0 && s->val != val && kind != S_SET) {
		if (!changed)
			snprintf(changed_name, sizeof changed_name, "%s", name);
		changed = 1;
		if (final_pass && !nerrors)
			error("phase error: value of '%s' changed between passes", name);
	}
	if (s->pass_def == 0)
		changed = 1;
	s->val = val;
	s->kind = kind;
	s->pass_def = pass;
	s->file = cur_file;
	s->line = cur_line;
	s->rb = g_def_rb;
	g_def_rb = 0;
}

static Glob *glob_find(const char *name)
{
	int i;
	for (i = 0; i < nglobs; i++)
		if (case_fold() ? ieq(globs[i].name, name) : !strcmp(globs[i].name, name))
			return &globs[i];
	return NULL;
}

static Glob *glob_add(const char *name)
{
	Glob *g = glob_find(name);
	if (g)
		return g;
	if (nglobs == cglobs) {
		cglobs = cglobs ? cglobs * 2 : 32;
		globs = realloc(globs, sizeof *globs * cglobs);
		if (!globs)
			fatal("out of memory");
	}
	g = &globs[nglobs++];
	memset(g, 0, sizeof *g);
	g->name = xstrdup(name);
	g->file = cur_file;
	g->line = cur_line;
	g->kind = S_NUM;
	return g;
}

/* lookup result flags */
static int g_undef, g_fwd;

static long lookup(const char *name)
{
	char kb[160];
	const char *key = symkey(name, kb, sizeof kb);
	Sym *s = find(symtab, key, case_fold());
	g_rb = 0;
	g_mod = MOD_NONE;
	if (s && s->pass_def > 0) {
		if (s->pass_def != pass)
			g_fwd = 1;
		g_rb = s->rb;
		return s->val;
	}
	if (objmode) {
		Glob *gl = glob_find(name);
		if (gl && (gl->is_ext || gl->is_globl)) {
			g_rb = RB_EXT + (int)(gl - globs);
			return 0;
		}
	}
	if (predef_on && (s = find(predef, name, 1)))
		return s->val;
	g_undef = 1;
	g_fwd = 1;
	if (final_pass)
		soft_error("undefined symbol '%s'", name);
	return 0;
}

/* ------------------------------------------------- areas / location */

enum { SP_CODE, SP_DATA, SP_IDATA, SP_BIT, SP_XDATA };
typedef struct Area {
	char name[64];
	int abs, space;
	long pc, hi, base;
	int align; /* object mode: AL_* placement constraint */
	int decl;  /* named by an .area directive */
	unsigned char *buf, *bused; /* object mode: contents by offset */
} Area;
enum { AL_UNIT, AL_PAGE, AL_INPAGE, AL_INBLOCK, AL_BITADDR };
static const char *alname[] = { "UNIT", "PAGE", "INPAGE", "INBLOCK", "BITADDRESSABLE" };
static Area areas[64];
static int nareas, cur_area;
static long line_pc;

static int area_find(const char *name, int create, int abs, int space)
{
	int i;
	for (i = 0; i < nareas; i++)
		if (ieq(areas[i].name, name))
			return i;
	if (!create)
		return -1;
	if (nareas >= 64)
		error("too many areas");
	memset(&areas[nareas], 0, sizeof areas[0]);
	snprintf(areas[nareas].name, sizeof areas[0].name, "%s", name);
	areas[nareas].abs = abs;
	areas[nareas].space = space;
	return nareas++;
}

static long loc(void) { return areas[cur_area].base + areas[cur_area].pc; }
static int area_rb(int i) { return objmode && !areas[i].abs ? i + 1 : 0; }

/* object mode: relocations and reserved absolute ranges of the final pass */
enum { R_ABS8, R_LO, R_HI, R_ABS16, R_A11 };
static const char *rname[] = { "ABS8", "LO", "HI", "ABS16", "A11" };
typedef struct Reloc {
	int area, type, rb;
	long off, addend;
} Reloc;
static Reloc *relocs;
static int nrelocs, crelocs;
typedef struct Res {
	int area;
	long lo, n;
} Res;
static Res *resv;
static int nresv, cresv;

static void add_reloc(int type, int rb, long addend)
{
	if (!final_pass || !objmode)
		return;
	if (nrelocs == crelocs) {
		crelocs = crelocs ? crelocs * 2 : 64;
		relocs = realloc(relocs, sizeof *relocs * crelocs);
		if (!relocs)
			fatal("out of memory");
	}
	relocs[nrelocs].area = cur_area;
	relocs[nrelocs].type = type;
	relocs[nrelocs].rb = rb;
	relocs[nrelocs].off = areas[cur_area].pc;
	relocs[nrelocs].addend = addend;
	nrelocs++;
}

/* -------------------------------------------------------------- image */

static unsigned char img[65536];
static unsigned char used[65536];
static long img_lo = 65536, img_hi = -1;
static unsigned char lbytes[4096];
static int nlbytes;
static long laddr;

static void advance(long n)
{
	Area *a = &areas[cur_area];
	if (objmode && final_pass && a->abs && n > 0) {
		if (nresv && resv[nresv - 1].area == cur_area && resv[nresv - 1].lo + resv[nresv - 1].n == a->pc)
			resv[nresv - 1].n += n;
		else {
			if (nresv == cresv) {
				cresv = cresv ? cresv * 2 : 64;
				resv = realloc(resv, sizeof *resv * cresv);
				if (!resv)
					fatal("out of memory");
			}
			resv[nresv].area = cur_area;
			resv[nresv].lo = a->pc;
			resv[nresv].n = n;
			nresv++;
		}
	}
	a->pc += n;
	if (a->pc > a->hi)
		a->hi = a->pc;
}

static void emit(long b)
{
	Area *a = &areas[cur_area];
	long addr = loc();
	if (a->space != SP_CODE)
		error("code or data bytes are not allowed in a %s segment", a->name);
	if (addr > 0xFFFF)
		error("code address 0x%lX is beyond 64K", addr);
	if (final_pass && objmode) {
		long o = a->pc;
		if (!a->buf) {
			a->buf = xmalloc(65536);
			a->bused = xmalloc(65536);
			memset(a->bused, 0, 65536);
		}
		if (o > 0xFFFF)
			error("segment %s is larger than 64K", a->name);
		if (a->bused[o])
			warn("code at offset 0x%04lX of %s overwrites earlier code", o, a->name);
		a->buf[o] = (unsigned char)b;
		a->bused[o] = 1;
		if (nlbytes < (int)sizeof lbytes)
			lbytes[nlbytes++] = (unsigned char)b;
	} else if (final_pass) {
		if (used[addr])
			warn("code at 0x%04lX overwrites earlier code", addr);
		img[addr] = (unsigned char)b;
		used[addr] = 1;
		if (addr < img_lo)
			img_lo = addr;
		if (addr > img_hi)
			img_hi = addr;
		if (nlbytes < (int)sizeof lbytes)
			lbytes[nlbytes++] = (unsigned char)b;
	}
	advance(1);
}

/* ------------------------------------------------------- expressions */

static const char *ep; /* expression cursor */

static int word_at(const char *p, const char *w)
{
	size_t n = strlen(w);
	size_t i;
	for (i = 0; i < n; i++)
		if (toupper((unsigned char)p[i]) != w[i])
			return 0;
	return !is_idc((unsigned char)p[n]);
}

static int try_word(const char *w)
{
	const char *p = skipws(ep);
	if (word_at(p, w)) {
		ep = p + strlen(w);
		return 1;
	}
	return 0;
}

static int digval(int c)
{
	if (isdigit(c))
		return c - '0';
	if (isalpha(c))
		return toupper(c) - 'A' + 10;
	return 99;
}

static int conv(const char *s, size_t n, int radix, long *out)
{
	long v = 0;
	size_t i;
	if (n == 0)
		return 0;
	for (i = 0; i < n; i++) {
		int d = digval((unsigned char)s[i]);
		if (d >= radix)
			return 0;
		v = v * radix + d;
		if (v > 0xFFFFFFFL)
			return 0;
	}
	*out = v;
	return 1;
}

/* numbers: 0FFH 1010B 17O 17Q 99D 99, 0x.. 0b.. 0o.. 0q.. 0d.. 0h.. */
static int parse_number(const char *s, size_t n, long *out)
{
	int last = toupper((unsigned char)s[n - 1]);
	int r = 10;
	size_t m = n;
	if (last == 'H') r = 16, m--;
	else if (last == 'B') r = 2, m--;
	else if (last == 'O' || last == 'Q') r = 8, m--;
	else if (last == 'D') r = 10, m--;
	if (conv(s, m, r, out))
		return 1;
	if (n > 2 && s[0] == '0') {
		int c = toupper((unsigned char)s[1]);
		r = c == 'X' || c == 'H' ? 16 : c == 'B' ? 2 : c == 'O' || c == 'Q' ? 8 : c == 'D' ? 10 : 0;
		if (r && conv(s + 2, n - 2, r, out))
			return 1;
	}
	return 0;
}

static long expr0(void);

static long bitaddr(long byte, long bit)
{
	if (bit < 0 || bit > 7)
		error("bit number %ld is not 0..7", bit);
	if (byte >= 0x20 && byte <= 0x2F)
		return (byte - 0x20) * 8 + bit;
	if (byte >= 0x80 && byte <= 0xFF && (byte & 7) == 0)
		return byte + bit;
	error("address 0x%02lX is not bit-addressable", byte);
	return 0;
}

static long primary(void)
{
	long v = 0;
	const char *p;
	int rb = 0, md = MOD_NONE;
	ep = skipws(ep);
	p = ep;
	if (*p == '(') {
		ep++;
		v = expr0();
		rb = g_rb, md = g_mod;
		ep = skipws(ep);
		if (*ep != ')')
			error("missing ')'");
		ep++;
	} else if (*p == '\'' || *p == '"') {
		char q = *p;
		if (dialect == D_SDAS && q == '\'') {
			if (!p[1])
				error("missing character after '");
			v = (unsigned char)p[1];
			ep = p + 2;
			if (*ep == '\'')
				ep++;
		} else {
			int n = 0;
			p++;
			for (;;) {
				if (!*p)
					error("unterminated string");
				if (*p == q) {
					if (p[1] == q)
						p++;
					else
						break;
				}
				v = (v << 8) | (unsigned char)*p;
				n++;
				p++;
			}
			ep = p + 1;
			if (n == 0)
				error("empty character constant");
			if (n > 2)
				error("string of %d characters used as a number", n);
		}
	} else if (isdigit((unsigned char)*p)) {
		const char *s = p;
		while (isalnum((unsigned char)*p))
			p++;
		if (*p == '$') { /* local label n$ */
			char nm[64];
			size_t l = (size_t)(p + 1 - s);
			if (l >= sizeof nm)
				error("label too long");
			memcpy(nm, s, l);
			nm[l] = 0;
			ep = p + 1;
			v = lookup(nm);
			rb = g_rb;
		} else {
			if (!parse_number(s, (size_t)(p - s), &v))
				error("bad number '%.*s'", (int)(p - s), s);
			ep = p;
		}
	} else if (*p == '$' && !is_idc((unsigned char)p[1])) {
		ep++;
		v = line_pc;
		rb = area_rb(cur_area);
	} else if (*p == '.' && !is_idc((unsigned char)p[1]) && p[1] != '.') {
		ep++;
		v = line_pc;
		rb = area_rb(cur_area);
	} else if (is_id1((unsigned char)*p)) {
		char nm[128];
		size_t l;
		while (is_idc((unsigned char)*p))
			p++;
		l = (size_t)(p - ep);
		if (l >= sizeof nm)
			error("name too long");
		memcpy(nm, ep, l);
		nm[l] = 0;
		ep = p;
		v = lookup(nm);
		rb = g_rb;
	} else if (!*p) {
		error("missing operand");
	} else {
		error("unexpected '%c' in expression", *p);
	}
	/* bit selection: byte.bit */
	ep = skipws(ep);
	if (*ep == '.' && (isalnum((unsigned char)ep[1]) || ep[1] == '_' || ep[1] == '(')) {
		long bit;
		int u = g_undef;
		ep++;
		g_undef = 0;
		bit = primary();
		if (rb || md || g_rb || g_mod)
			g_relbad = 1;
		if (!g_undef && !u)
			v = bitaddr(v, bit);
		g_undef |= u;
	}
	g_rb = rb;
	g_mod = md;
	return v;
}

/* combine relocation tags of a binary operation (op '+', '-' or other) */
static void tag2(int lrb, int lmod, int op)
{
	int rrb = g_rb, rmod = g_mod;
	if (lmod || rmod) {
		if (lrb || rrb || op != '+')
			g_relbad = 1; /* only a constant may be added to LOW/HIGH of a constant */
		g_rb = 0, g_mod = MOD_NONE;
		return;
	}
	g_mod = MOD_NONE;
	if (op == '+') {
		if (lrb && rrb)
			g_relbad = 1;
		g_rb = lrb ? lrb : rrb;
	} else if (op == '-') {
		if (rrb && !(rrb == lrb && rrb < RB_EXT))
			g_relbad = 1;
		g_rb = rrb ? 0 : lrb;
	} else {
		if (lrb || rrb)
			g_relbad = 1;
		g_rb = 0;
	}
}

static long unary(void);

/* LOW / HIGH: a relocatable operand keeps its full value as the addend */
static long lohi(int md)
{
	long v = unary();
	if (g_mod)
		g_relbad = 1;
	if (g_rb) {
		g_mod = md;
		return v;
	}
	g_mod = MOD_NONE;
	return md == MOD_LO ? v & 0xFF : (v >> 8) & 0xFF;
}

static long unary(void)
{
	const char *p = skipws(ep);
	long v;
	if (*p == '-') { ep = p + 1; v = -unary(); if (g_rb || g_mod) g_relbad = 1; return v; }
	if (*p == '+') { ep = p + 1; return unary(); }
	if (*p == '~') { ep = p + 1; v = ~unary(); if (g_rb || g_mod) g_relbad = 1; return v; }
	if (*p == '<' && p[1] != '<' && p[1] != '>' && p[1] != '=') { ep = p + 1; return lohi(MOD_LO); }
	if (*p == '>' && p[1] != '>' && p[1] != '=') { ep = p + 1; return lohi(MOD_HI); }
	ep = p;
	if (try_word("HIGH")) return lohi(MOD_HI);
	if (try_word("LOW")) return lohi(MOD_LO);
	return primary();
}

static long mul(void)
{
	long v = unary();
	for (;;) {
		const char *p = skipws(ep);
		long r;
		int lrb = g_rb, lmod = g_mod;
		if (*p == '*') { ep = p + 1; v *= unary(); tag2(lrb, lmod, '*'); }
		else if (*p == '/' || *p == '%' || (ep = p, try_word("MOD"))) {
			int isdiv = *p == '/';
			if (*p == '/' || *p == '%')
				ep = p + 1;
			r = unary();
			tag2(lrb, lmod, '/');
			if (r == 0) {
				if (final_pass && !g_undef)
					error("division by zero");
				v = 0;
			} else
				v = isdiv ? v / r : v % r;
		} else if (p[0] == '<' && p[1] == '<') { ep = p + 2; v <<= unary(); tag2(lrb, lmod, 's'); }
		else if (p[0] == '>' && p[1] == '>') { ep = p + 2; v >>= unary(); tag2(lrb, lmod, 's'); }
		else if ((ep = p, try_word("SHL"))) { v <<= unary(); tag2(lrb, lmod, 's'); }
		else if ((ep = p, try_word("SHR"))) { v = (long)((unsigned long)(v & 0xFFFFFFFFL) >> unary()); tag2(lrb, lmod, 's'); }
		else { ep = p; g_rb = lrb, g_mod = lmod; return v; }
	}
}

static long add_(void)
{
	long v = mul();
	for (;;) {
		const char *p = skipws(ep);
		int lrb = g_rb, lmod = g_mod;
		if (*p == '+') { ep = p + 1; v += mul(); tag2(lrb, lmod, '+'); }
		else if (*p == '-') { ep = p + 1; v -= mul(); tag2(lrb, lmod, '-'); }
		else { ep = p; g_rb = lrb, g_mod = lmod; return v; }
	}
}

#define TRUTH(x) ((x) ? 0xFFFFL : 0L)
static long cmp(void)
{
	long v = add_();
	for (;;) {
		const char *p = skipws(ep);
		long r;
		int lrb = g_rb, lmod = g_mod;
		ep = p;
		if (try_word("EQ") || (p[0] == '=' && p[1] == '=' && (ep = p + 2)) || (p[0] == '=' && (ep = p + 1)))
			r = add_(), tag2(lrb, lmod, 'c'), v = TRUTH((v & 0xFFFF) == (r & 0xFFFF));
		else if (try_word("NE") || (p[0] == '<' && p[1] == '>' && (ep = p + 2)) || (p[0] == '!' && p[1] == '=' && (ep = p + 2)))
			r = add_(), tag2(lrb, lmod, 'c'), v = TRUTH((v & 0xFFFF) != (r & 0xFFFF));
		else if (try_word("LE") || (p[0] == '<' && p[1] == '=' && (ep = p + 2)))
			r = add_(), tag2(lrb, lmod, 'c'), v = TRUTH((v & 0xFFFF) <= (r & 0xFFFF));
		else if (try_word("GE") || (p[0] == '>' && p[1] == '=' && (ep = p + 2)))
			r = add_(), tag2(lrb, lmod, 'c'), v = TRUTH((v & 0xFFFF) >= (r & 0xFFFF));
		else if (try_word("LT") || (p[0] == '<' && p[1] != '<' && (ep = p + 1)))
			r = add_(), tag2(lrb, lmod, 'c'), v = TRUTH((v & 0xFFFF) < (r & 0xFFFF));
		else if (try_word("GT") || (p[0] == '>' && p[1] != '>' && (ep = p + 1)))
			r = add_(), tag2(lrb, lmod, 'c'), v = TRUTH((v & 0xFFFF) > (r & 0xFFFF));
		else { ep = p; g_rb = lrb, g_mod = lmod; return v; }
	}
}

static long not_(void)
{
	if (try_word("NOT")) {
		long v = ~not_() & 0xFFFF;
		if (g_rb || g_mod)
			g_relbad = 1;
		return v;
	}
	return cmp();
}

static long and_(void)
{
	long v = not_();
	for (;;) {
		const char *p = skipws(ep);
		int lrb = g_rb, lmod = g_mod;
		if (*p == '&' && p[1] != '&') { ep = p + 1; v &= not_(); tag2(lrb, lmod, '&'); }
		else if ((ep = p, try_word("AND"))) { v &= not_(); tag2(lrb, lmod, '&'); }
		else { ep = p; g_rb = lrb, g_mod = lmod; return v; }
	}
}

static long expr0(void)
{
	long v = and_();
	for (;;) {
		const char *p = skipws(ep);
		int lrb = g_rb, lmod = g_mod;
		if (*p == '|') { ep = p + 1; v |= and_(); tag2(lrb, lmod, '|'); }
		else if (*p == '^') { ep = p + 1; v ^= and_(); tag2(lrb, lmod, '|'); }
		else if ((ep = p, try_word("OR"))) { v |= and_(); tag2(lrb, lmod, '|'); }
		else if ((ep = p, try_word("XOR"))) { v ^= and_(); tag2(lrb, lmod, '|'); }
		else { ep = p; g_rb = lrb, g_mod = lmod; return v; }
	}
}

/* evaluate a complete expression string */
static long eval(const char *s, int *undef, int *fwd)
{
	long v;
	g_undef = g_fwd = 0;
	g_rb = g_mod = g_relbad = 0;
	ep = s;
	if (!*skipws(s))
		error("missing expression");
	v = expr0();
	ep = skipws(ep);
	if (*ep)
		error("unexpected '%s' after expression", ep);
	if (g_relbad && objmode && final_pass)
		error("expression is too complex for a relocatable or external value");
	if (undef) *undef = g_undef;
	if (fwd) *fwd = g_fwd;
	return v;
}

static long eval_defined(const char *s, const char *what)
{
	int u, f;
	long v = eval(s, &u, &f);
	if (u && !final_pass)
		return v;
	(void)what;
	return v;
}

/* ------------------------------------------------------ text helpers */

/* end of a quoted string starting at p (p points to quote); NULL if none */
static const char *quote_end(const char *p)
{
	char q = *p++;
	for (; *p; p++)
		if (*p == q) {
			if (p[1] == q)
				p++;
			else
				return p;
		}
	return NULL;
}

/* remove a ';' comment, respecting quotes */
static void strip_comment(char *s)
{
	char *p = s;
	while (*p) {
		if (*p == '\'' && dialect == D_SDAS) {
			if (p[1])
				p += 2;
			else
				p++;
			continue;
		}
		if (*p == '\'' || *p == '"') {
			const char *e = quote_end(p);
			if (!e)
				return;
			p = (char *)e + 1;
			continue;
		}
		if (*p == ';') {
			*p = 0;
			break;
		}
		p++;
	}
	rtrim(s);
}

/* split operands at top-level commas */
static int split_ops(char *s, char **out, int max)
{
	int n = 0, depth = 0;
	char *p = (char *)skipws(s), *start = p;
	if (!*p)
		return 0;
	while (1) {
		if (*p == '\'' && dialect == D_SDAS) {
			p += p[1] ? 2 : 1;
			continue;
		}
		if (*p == '\'' || *p == '"') {
			const char *e = quote_end(p);
			if (!e)
				error("unterminated string");
			p = (char *)e + 1;
			continue;
		}
		if (*p == '(')
			depth++;
		else if (*p == ')')
			depth--;
		if (!*p || (*p == ',' && depth == 0)) {
			char *e = p, c = *p;
			*e = 0;
			if (n >= max)
				error("too many operands");
			start = (char *)skipws(start);
			rtrim(start);
			out[n++] = start;
			if (!c)
				break;
			p++;
			start = p;
			continue;
		}
		p++;
	}
	return n;
}

/* ------------------------------------------------------ line sources */

typedef struct BLine {
	char *text;
	const char *file;
	int line;
} BLine;

enum { FR_FILE, FR_EXP };
typedef struct Frame {
	int kind;
	FILE *fp;
	const char *file;
	int line;
	BLine *lines;
	int n, idx;
	int ifbase;
	int is_macro;
	char ctx[200];
} Frame;
static Frame frames[MAXDEPTH];
static int nframes;

static char **incdirs;
static int nincdirs;
static char **fnames;
static int nfnames;

static const char *intern_file(const char *f)
{
	int i;
	for (i = 0; i < nfnames; i++)
		if (!strcmp(fnames[i], f))
			return fnames[i];
	fnames = realloc(fnames, sizeof(char *) * (nfnames + 1));
	return fnames[nfnames++] = xstrdup(f);
}

/* if stack */
typedef struct IfEnt {
	char active, done, parent, else_seen;
	const char *file;
	int line;
} IfEnt;
static IfEnt ifs[MAXDEPTH];
static int nifs;
static int if_active(void) { return nifs == 0 || ifs[nifs - 1].active; }

static void push_file(FILE *fp, const char *name)
{
	Frame *f;
	if (nframes >= MAXDEPTH)
		error("include files nested too deeply");
	f = &frames[nframes++];
	memset(f, 0, sizeof *f);
	f->kind = FR_FILE;
	f->fp = fp;
	f->file = intern_file(name);
	f->ifbase = nifs;
}

static void pop_frame(void)
{
	Frame *f = &frames[--nframes];
	if (f->kind == FR_FILE)
		fclose(f->fp);
	else {
		int i;
		for (i = 0; i < f->n; i++)
			free(f->lines[i].text);
		free(f->lines);
		if (nifs > f->ifbase) {
			cur_file = ifs[f->ifbase].file;
			cur_line = ifs[f->ifbase].line;
			error("missing ENDIF in macro expansion");
			nifs = f->ifbase;
		}
	}
}

static int line_expanded;

/* next raw line; returns 0 at end of all input */
static int next_line(char *buf, size_t n)
{
	while (nframes) {
		Frame *f = &frames[nframes - 1];
		if (f->kind == FR_FILE) {
			if (fgets(buf, (int)n, f->fp)) {
				size_t l = strlen(buf);
				if (l == n - 1 && buf[l - 1] != '\n') {
					int c;
					while ((c = fgetc(f->fp)) != EOF && c != '\n')
						;
				}
				f->line++;
				cur_file = f->file;
				cur_line = f->line;
				line_expanded = 0;
				cur_ctx[0] = 0;
				rtrim(buf);
				return 1;
			}
		} else if (f->idx < f->n) {
			BLine *b = &f->lines[f->idx++];
			snprintf(buf, n, "%s", b->text);
			cur_file = b->file;
			cur_line = b->line;
			line_expanded = 1;
			snprintf(cur_ctx, sizeof cur_ctx, "%s", f->ctx);
			return 1;
		}
		pop_frame();
	}
	return 0;
}

static FILE *open_include(const char *name, char *found, size_t n)
{
	FILE *fp;
	int i;
	/* relative to the including file */
	if (name[0] != '/' && cur_file[0]) {
		const char *sl = strrchr(cur_file, '/');
		if (sl) {
			snprintf(found, n, "%.*s/%s", (int)(sl - cur_file), cur_file, name);
			if ((fp = fopen(found, "r")))
				return fp;
		}
	}
	snprintf(found, n, "%s", name);
	if ((fp = fopen(found, "r")))
		return fp;
	for (i = 0; i < nincdirs; i++) {
		snprintf(found, n, "%s/%s", incdirs[i], name);
		if ((fp = fopen(found, "r")))
			return fp;
	}
	return NULL;
}

/* ------------------------------------------------- predefined symbols */

static const struct { const char *n; int v; int k; } sfr8052[] = {
	{ "P0", 0x80, S_DATA }, { "SP", 0x81, S_DATA }, { "DPL", 0x82, S_DATA }, { "DPH", 0x83, S_DATA },
	{ "PCON", 0x87, S_DATA }, { "TCON", 0x88, S_DATA }, { "TMOD", 0x89, S_DATA }, { "TL0", 0x8A, S_DATA },
	{ "TL1", 0x8B, S_DATA }, { "TH0", 0x8C, S_DATA }, { "TH1", 0x8D, S_DATA }, { "P1", 0x90, S_DATA },
	{ "SCON", 0x98, S_DATA }, { "SBUF", 0x99, S_DATA }, { "P2", 0xA0, S_DATA }, { "IE", 0xA8, S_DATA },
	{ "P3", 0xB0, S_DATA }, { "IP", 0xB8, S_DATA }, { "T2CON", 0xC8, S_DATA }, { "RCAP2L", 0xCA, S_DATA },
	{ "RCAP2H", 0xCB, S_DATA }, { "TL2", 0xCC, S_DATA }, { "TH2", 0xCD, S_DATA }, { "PSW", 0xD0, S_DATA },
	{ "ACC", 0xE0, S_DATA }, { "B", 0xF0, S_DATA },
	{ "IT0", 0x88, S_BIT }, { "IE0", 0x89, S_BIT }, { "IT1", 0x8A, S_BIT }, { "IE1", 0x8B, S_BIT },
	{ "TR0", 0x8C, S_BIT }, { "TF0", 0x8D, S_BIT }, { "TR1", 0x8E, S_BIT }, { "TF1", 0x8F, S_BIT },
	{ "T2", 0x90, S_BIT }, { "T2EX", 0x91, S_BIT },
	{ "RI", 0x98, S_BIT }, { "TI", 0x99, S_BIT }, { "RB8", 0x9A, S_BIT }, { "TB8", 0x9B, S_BIT },
	{ "REN", 0x9C, S_BIT }, { "SM2", 0x9D, S_BIT }, { "SM1", 0x9E, S_BIT }, { "SM0", 0x9F, S_BIT },
	{ "EX0", 0xA8, S_BIT }, { "ET0", 0xA9, S_BIT }, { "EX1", 0xAA, S_BIT }, { "ET1", 0xAB, S_BIT },
	{ "ES", 0xAC, S_BIT }, { "ET2", 0xAD, S_BIT }, { "EA", 0xAF, S_BIT },
	{ "RXD", 0xB0, S_BIT }, { "TXD", 0xB1, S_BIT }, { "INT0", 0xB2, S_BIT }, { "INT1", 0xB3, S_BIT },
	{ "T0", 0xB4, S_BIT }, { "T1", 0xB5, S_BIT }, { "WR", 0xB6, S_BIT }, { "RD", 0xB7, S_BIT },
	{ "PX0", 0xB8, S_BIT }, { "PT0", 0xB9, S_BIT }, { "PX1", 0xBA, S_BIT }, { "PT1", 0xBB, S_BIT },
	{ "PS", 0xBC, S_BIT }, { "PT2", 0xBD, S_BIT },
	{ "CP_RL2", 0xC8, S_BIT }, { "C_T2", 0xC9, S_BIT }, { "TR2", 0xCA, S_BIT }, { "EXEN2", 0xCB, S_BIT },
	{ "TCLK", 0xCC, S_BIT }, { "RCLK", 0xCD, S_BIT }, { "EXF2", 0xCE, S_BIT }, { "TF2", 0xCF, S_BIT },
	{ "P", 0xD0, S_BIT }, { "OV", 0xD2, S_BIT }, { "RS0", 0xD3, S_BIT }, { "RS1", 0xD4, S_BIT },
	{ "F0", 0xD5, S_BIT }, { "AC", 0xD6, S_BIT }, { "CY", 0xD7, S_BIT },
	{ "AR0", 0, S_DATA }, { "AR1", 1, S_DATA }, { "AR2", 2, S_DATA }, { "AR3", 3, S_DATA },
	{ "AR4", 4, S_DATA }, { "AR5", 5, S_DATA }, { "AR6", 6, S_DATA }, { "AR7", 7, S_DATA },
	{ NULL, 0, 0 }
};

static void init_predef(void)
{
	int i;
	for (i = 0; sfr8052[i].n; i++)
		def_predef(sfr8052[i].n, sfr8052[i].v, sfr8052[i].k);
}

/* ------------------------------------------------------------ macros */

enum { M_MACRO, M_REPT, M_IRP, M_IRPC };
typedef struct Macro {
	struct Macro *next;
	char *name;
	int np;
	char **params;
	BLine *body;
	int nb;
} Macro;
static Macro *macros;
static int local_ctr;

static Macro *find_macro(const char *name)
{
	Macro *m;
	for (m = macros; m; m = m->next)
		if (case_fold() ? ieq(m->name, name) : !strcmp(m->name, name))
			return m;
	return NULL;
}

static void free_macros(void)
{
	while (macros) {
		Macro *m = macros;
		int i;
		macros = m->next;
		for (i = 0; i < m->np; i++)
			free(m->params[i]);
		for (i = 0; i < m->nb; i++)
			free(m->body[i].text);
		free(m->params);
		free(m->body);
		free(m->name);
		free(m);
	}
}

/* first keyword of a raw line (after a label), uppercased, for block scanning */
static void line_keywords(const char *raw, char *w1, char *w2, size_t n)
{
	char tmp[MAXLINE];
	const char *p;
	size_t i;
	snprintf(tmp, sizeof tmp, "%s", raw);
	strip_comment(tmp);
	w1[0] = w2[0] = 0;
	p = skipws(tmp);
	for (i = 0; (is_idc((unsigned char)*p) || *p == '.' || *p == '$') && i < n - 1; p++)
		w1[i++] = (char)toupper((unsigned char)*p);
	w1[i] = 0;
	if (*p == ':') {
		p++;
		if (*p == ':')
			p++;
		p = skipws(p);
		for (i = 0; (is_idc((unsigned char)*p) || *p == '.') && i < n - 1; p++)
			w1[i++] = (char)toupper((unsigned char)*p);
		w1[i] = 0;
	}
	p = skipws(p);
	for (i = 0; (is_idc((unsigned char)*p) || *p == '.') && i < n - 1; p++)
		w2[i++] = (char)toupper((unsigned char)*p);
	w2[i] = 0;
}

static int opens_block(const char *w1, const char *w2)
{
	return !strcmp(w1, "REPT") || !strcmp(w1, "IRP") || !strcmp(w1, "IRPC") || !strcmp(w1, "MACRO") ||
	       !strcmp(w2, "MACRO");
}

/* collect body lines up to the matching ENDM */
static BLine *collect_body(int *nout, const char *what)
{
	char buf[MAXLINE];
	BLine *b = NULL;
	int n = 0, cap = 0, depth = 1;
	const char *sf = cur_file;
	int sl = cur_line;
	while (next_line(buf, sizeof buf)) {
		char w1[32], w2[32];
		line_keywords(buf, w1, w2, sizeof w1);
		if (opens_block(w1, w2))
			depth++;
		else if (!strcmp(w1, "ENDM") && --depth == 0) {
			*nout = n;
			return b;
		}
		if (n == cap) {
			cap = cap ? cap * 2 : 16;
			b = realloc(b, sizeof *b * cap);
		}
		b[n].text = xstrdup(buf);
		b[n].file = cur_file;
		b[n].line = cur_line;
		n++;
	}
	cur_file = sf;
	cur_line = sl;
	fatal("missing ENDM for %s", what);
	return NULL;
}

/* parse macro-call / IRP arguments: commas at top level, <...> literals,
 * quoted strings, stop at ';'. Each argument loses one level of <>. */
static int parse_args(const char *p, char **out, int max)
{
	int n = 0;
	p = skipws(p);
	if (!*p || *p == ';')
		return 0;
	for (;;) {
		const char *s = p;
		int depth = 0;
		char *a;
		size_t l;
		while (*p) {
			if (*p == '\'' || *p == '"') {
				const char *e = quote_end(p);
				if (!e)
					error("unterminated quoted macro argument");
				p = e + 1;
				continue;
			}
			if (*p == '<')
				depth++;
			else if (*p == '>') {
				if (depth == 0)
					error("unmatched literal bracket '>'");
				depth--;
			} else if (depth == 0 && (*p == ',' || *p == ';'))
				break;
			p++;
		}
		if (depth)
			error("unterminated literal bracket '<'");
		s = skipws(s);
		l = (size_t)(p - s);
		while (l && isspace((unsigned char)s[l - 1]))
			l--;
		if (l >= 2 && s[0] == '<' && s[l - 1] == '>') {
			/* strip only if the first '<' matches the last '>' */
			int d = 0;
			size_t i;
			int ok = 1;
			for (i = 0; i < l; i++) {
				if (s[i] == '\'' || s[i] == '"') {
					const char *e = quote_end(s + i);
					i = (size_t)(e - s);
					continue;
				}
				if (s[i] == '<')
					d++;
				else if (s[i] == '>' && --d == 0 && i != l - 1)
					ok = 0;
			}
			if (ok)
				s++, l -= 2;
		}
		a = xstrndup(s, l);
		if (n >= max)
			error("too many macro arguments");
		out[n++] = a;
		if (*p != ',')
			break;
		p++;
	}
	return n;
}

/* substitute parameters into a body line */
static void subst(const char *s, char **names, char **vals, int n, char *out, size_t cap, int reduce_amp)
{
	size_t o = 0;
	char q = 0;
	int amp = 0;
#define PUT(c) do { if (o + 1 < cap) out[o++] = (c); } while (0)
	while (*s) {
		char c = *s;
		if (!q && c == ';') {
			while (*s)
				PUT(*s++);
			break;
		}
		if (c == '&') {
			int k = 0;
			while (*s == '&')
				k++, s++;
			if (reduce_amp)
				k--;
			while (k-- > 0)
				PUT('&');
			amp = 1;
			continue;
		}
		if (q) {
			if (c == q) {
				if (s[1] == q) {
					PUT(c);
					PUT(c);
					s += 2;
					amp = 0;
					continue;
				}
				q = 0;
			}
		} else if (c == '\'' || c == '"') {
			q = c;
			PUT(c);
			s++;
			amp = 0;
			continue;
		}
		if (isdigit((unsigned char)c)) {
			while (is_idc((unsigned char)*s))
				PUT(*s++);
			amp = 0;
			continue;
		}
		if (is_id1((unsigned char)c)) {
			const char *w = s;
			size_t l;
			int i, hit = -1;
			while (is_idc((unsigned char)*s))
				s++;
			l = (size_t)(s - w);
			for (i = 0; i < n; i++)
				if (strlen(names[i]) == l &&
				    (case_fold() ? !strncasecmp_portable(names[i], w, l) : !strncmp(names[i], w, l))) {
					hit = i;
					break;
				}
			if (hit >= 0 && (!q || amp)) {
				const char *v = vals[hit];
				while (*v)
					PUT(*v++);
			} else
				while (w < s)
					PUT(*w++);
			amp = 0;
			continue;
		}
		PUT(c);
		s++;
		amp = 0;
	}
	out[o] = 0;
#undef PUT
}

static void push_expansion(BLine *lines, int n, const char *ctx, int is_macro)
{
	Frame *f;
	if (nframes >= MAXDEPTH)
		error("macro expansions nested too deeply");
	f = &frames[nframes++];
	memset(f, 0, sizeof *f);
	f->kind = FR_EXP;
	f->lines = lines;
	f->n = n;
	f->ifbase = nifs;
	f->is_macro = is_macro;
	snprintf(f->ctx, sizeof f->ctx, "%s", ctx);
}

/* expand body with params; appends to *lines */
static void expand_into(BLine **lines, int *n, int *cap, BLine *body, int nb, char **names, char **vals, int np,
                        int reduce_amp)
{
	char *nm[MAXARGS * 2], *vl[MAXARGS * 2];
	char lbuf[MAXARGS][16];
	int i, k = np, nloc = 0;
	for (i = 0; i < np; i++)
		nm[i] = names[i], vl[i] = vals[i];
	/* LOCAL declarations */
	for (i = 0; i < nb; i++) {
		char w1[32], w2[32];
		line_keywords(body[i].text, w1, w2, sizeof w1);
		if (!strcmp(w1, "LOCAL")) {
			char tmp[MAXLINE], *ops[MAXARGS];
			const char *p;
			int j, c;
			snprintf(tmp, sizeof tmp, "%s", body[i].text);
			strip_comment(tmp);
			p = skipws(tmp);
			p = skipws(p + 5);
			c = split_ops((char *)p, ops, MAXARGS);
			for (j = 0; j < c && nloc < MAXARGS && k < MAXARGS * 2; j++) {
				snprintf(lbuf[nloc], sizeof lbuf[0], "??%04X", local_ctr++ & 0xFFFF);
				nm[k] = ops[j];
				vl[k] = lbuf[nloc++];
				k++;
			}
			/* names point into tmp: copy them */
			for (j = k - c; j < k; j++)
				nm[j] = xstrdup(nm[j]);
		}
	}
	for (i = 0; i < nb; i++) {
		char out[MAXLINE], w1[32], w2[32];
		line_keywords(body[i].text, w1, w2, sizeof w1);
		if (!strcmp(w1, "LOCAL"))
			continue;
		subst(body[i].text, nm, vl, k, out, sizeof out, reduce_amp);
		if (*n == *cap) {
			*cap = *cap ? *cap * 2 : 16;
			*lines = realloc(*lines, sizeof **lines * *cap);
		}
		(*lines)[*n].text = xstrdup(out);
		(*lines)[*n].file = body[i].file;
		(*lines)[*n].line = body[i].line;
		(*n)++;
	}
	for (i = np; i < k; i++)
		free(nm[i]);
}

/* ------------------------------------------------------ instructions */

enum { O_NONE, O_A, O_AB, O_C, O_DPTR, O_ATDPTR, O_ATADPTR, O_ATAPC, O_RN, O_ATRI, O_IMM, O_NBIT, O_EXPR };
/* table operand kinds */
enum { K_NONE, K_A, K_AB, K_C, K_DPTR, K_ATDPTR, K_ATADPTR, K_ATAPC, K_RN, K_ATRI, K_IMM, K_IMM16, K_NBIT,
       K_DIR, K_BIT, K_REL, K_A11, K_A16 };

typedef struct Opnd {
	int t;
	long v;
	int reg;
	int undef, fwd;
	int rb, mod; /* object mode: relocation base and LOW/HIGH */
} Opnd;

typedef struct Ins {
	const char *mn;
	unsigned char k[3];
	unsigned char opc;
} Ins;

static const Ins itab[] = {
	{ "NOP", { 0 }, 0x00 }, { "AJMP", { K_A11 }, 0x01 }, { "LJMP", { K_A16 }, 0x02 }, { "RR", { K_A }, 0x03 },
	{ "INC", { K_A }, 0x04 }, { "INC", { K_DIR }, 0x05 }, { "INC", { K_ATRI }, 0x06 }, { "INC", { K_RN }, 0x08 },
	{ "INC", { K_DPTR }, 0xA3 },
	{ "JBC", { K_BIT, K_REL }, 0x10 }, { "ACALL", { K_A11 }, 0x11 }, { "LCALL", { K_A16 }, 0x12 },
	{ "RRC", { K_A }, 0x13 },
	{ "DEC", { K_A }, 0x14 }, { "DEC", { K_DIR }, 0x15 }, { "DEC", { K_ATRI }, 0x16 }, { "DEC", { K_RN }, 0x18 },
	{ "JB", { K_BIT, K_REL }, 0x20 }, { "RET", { 0 }, 0x22 }, { "RL", { K_A }, 0x23 },
	{ "ADD", { K_A, K_IMM }, 0x24 }, { "ADD", { K_A, K_DIR }, 0x25 }, { "ADD", { K_A, K_ATRI }, 0x26 },
	{ "ADD", { K_A, K_RN }, 0x28 },
	{ "JNB", { K_BIT, K_REL }, 0x30 }, { "RETI", { 0 }, 0x32 }, { "RLC", { K_A }, 0x33 },
	{ "ADDC", { K_A, K_IMM }, 0x34 }, { "ADDC", { K_A, K_DIR }, 0x35 }, { "ADDC", { K_A, K_ATRI }, 0x36 },
	{ "ADDC", { K_A, K_RN }, 0x38 },
	{ "JC", { K_REL }, 0x40 },
	{ "ORL", { K_DIR, K_A }, 0x42 }, { "ORL", { K_DIR, K_IMM }, 0x43 }, { "ORL", { K_A, K_IMM }, 0x44 },
	{ "ORL", { K_A, K_DIR }, 0x45 }, { "ORL", { K_A, K_ATRI }, 0x46 }, { "ORL", { K_A, K_RN }, 0x48 },
	{ "ORL", { K_C, K_BIT }, 0x72 }, { "ORL", { K_C, K_NBIT }, 0xA0 },
	{ "JNC", { K_REL }, 0x50 },
	{ "ANL", { K_DIR, K_A }, 0x52 }, { "ANL", { K_DIR, K_IMM }, 0x53 }, { "ANL", { K_A, K_IMM }, 0x54 },
	{ "ANL", { K_A, K_DIR }, 0x55 }, { "ANL", { K_A, K_ATRI }, 0x56 }, { "ANL", { K_A, K_RN }, 0x58 },
	{ "ANL", { K_C, K_BIT }, 0x82 }, { "ANL", { K_C, K_NBIT }, 0xB0 },
	{ "JZ", { K_REL }, 0x60 },
	{ "XRL", { K_DIR, K_A }, 0x62 }, { "XRL", { K_DIR, K_IMM }, 0x63 }, { "XRL", { K_A, K_IMM }, 0x64 },
	{ "XRL", { K_A, K_DIR }, 0x65 }, { "XRL", { K_A, K_ATRI }, 0x66 }, { "XRL", { K_A, K_RN }, 0x68 },
	{ "JNZ", { K_REL }, 0x70 }, { "JMP", { K_ATADPTR }, 0x73 },
	{ "MOV", { K_A, K_IMM }, 0x74 }, { "MOV", { K_DIR, K_IMM }, 0x75 }, { "MOV", { K_ATRI, K_IMM }, 0x76 },
	{ "MOV", { K_RN, K_IMM }, 0x78 },
	{ "SJMP", { K_REL }, 0x80 }, { "MOVC", { K_A, K_ATAPC }, 0x83 }, { "DIV", { K_AB }, 0x84 },
	{ "MOV", { K_DIR, K_DIR }, 0x85 }, { "MOV", { K_DIR, K_ATRI }, 0x86 }, { "MOV", { K_DIR, K_RN }, 0x88 },
	{ "MOV", { K_DPTR, K_IMM16 }, 0x90 }, { "MOV", { K_BIT, K_C }, 0x92 }, { "MOVC", { K_A, K_ATADPTR }, 0x93 },
	{ "SUBB", { K_A, K_IMM }, 0x94 }, { "SUBB", { K_A, K_DIR }, 0x95 }, { "SUBB", { K_A, K_ATRI }, 0x96 },
	{ "SUBB", { K_A, K_RN }, 0x98 },
	{ "MOV", { K_C, K_BIT }, 0xA2 }, { "MUL", { K_AB }, 0xA4 },
	{ "MOV", { K_ATRI, K_DIR }, 0xA6 }, { "MOV", { K_RN, K_DIR }, 0xA8 },
	{ "CPL", { K_BIT }, 0xB2 }, { "CPL", { K_C }, 0xB3 },
	{ "CJNE", { K_A, K_IMM, K_REL }, 0xB4 }, { "CJNE", { K_A, K_DIR, K_REL }, 0xB5 },
	{ "CJNE", { K_ATRI, K_IMM, K_REL }, 0xB6 }, { "CJNE", { K_RN, K_IMM, K_REL }, 0xB8 },
	{ "PUSH", { K_DIR }, 0xC0 }, { "CLR", { K_BIT }, 0xC2 }, { "CLR", { K_C }, 0xC3 }, { "SWAP", { K_A }, 0xC4 },
	{ "XCH", { K_A, K_DIR }, 0xC5 }, { "XCH", { K_A, K_ATRI }, 0xC6 }, { "XCH", { K_A, K_RN }, 0xC8 },
	{ "POP", { K_DIR }, 0xD0 }, { "SETB", { K_BIT }, 0xD2 }, { "SETB", { K_C }, 0xD3 }, { "DA", { K_A }, 0xD4 },
	{ "DJNZ", { K_DIR, K_REL }, 0xD5 }, { "XCHD", { K_A, K_ATRI }, 0xD6 }, { "DJNZ", { K_RN, K_REL }, 0xD8 },
	{ "MOVX", { K_A, K_ATDPTR }, 0xE0 }, { "MOVX", { K_A, K_ATRI }, 0xE2 }, { "CLR", { K_A }, 0xE4 },
	{ "MOV", { K_A, K_DIR }, 0xE5 }, { "MOV", { K_A, K_ATRI }, 0xE6 }, { "MOV", { K_A, K_RN }, 0xE8 },
	{ "MOVX", { K_ATDPTR, K_A }, 0xF0 }, { "MOVX", { K_ATRI, K_A }, 0xF2 }, { "CPL", { K_A }, 0xF4 },
	{ "MOV", { K_DIR, K_A }, 0xF5 }, { "MOV", { K_ATRI, K_A }, 0xF6 }, { "MOV", { K_RN, K_A }, 0xF8 },
	{ NULL, { 0 }, 0 }
};

static int is_mnemonic(const char *w)
{
	int i;
	if (ieq(w, "CALL"))
		return 1;
	for (i = 0; itab[i].mn; i++)
		if (ieq(itab[i].mn, w))
			return 1;
	return 0;
}

static void parse_operand(const char *s, Opnd *o)
{
	char u[64];
	size_t i, j = 0;
	memset(o, 0, sizeof *o);
	for (i = 0; s[i] && j < sizeof u - 1; i++)
		if (!isspace((unsigned char)s[i]))
			u[j++] = (char)toupper((unsigned char)s[i]);
	u[j] = 0;
	if (!strcmp(u, "A")) { o->t = O_A; return; }
	if (!strcmp(u, "AB")) { o->t = O_AB; return; }
	if (!strcmp(u, "C")) { o->t = O_C; return; }
	if (!strcmp(u, "DPTR")) { o->t = O_DPTR; return; }
	if (!strcmp(u, "@DPTR")) { o->t = O_ATDPTR; return; }
	if (!strcmp(u, "@A+DPTR")) { o->t = O_ATADPTR; return; }
	if (!strcmp(u, "@A+PC")) { o->t = O_ATAPC; return; }
	if (u[0] == 'R' && u[1] >= '0' && u[1] <= '7' && !u[2]) { o->t = O_RN; o->reg = u[1] - '0'; return; }
	if (u[0] == '@' && u[1] == 'R' && (u[2] == '0' || u[2] == '1') && !u[3]) {
		o->t = O_ATRI;
		o->reg = u[2] - '0';
		return;
	}
	if (u[0] == '@')
		error("bad indirect operand '%s'", s);
	if (s[0] == '#') { o->t = O_IMM; o->v = eval(s + 1, &o->undef, &o->fwd); }
	else if (s[0] == '/') { o->t = O_NBIT; o->v = eval(s + 1, &o->undef, &o->fwd); }
	else { o->t = O_EXPR; o->v = eval(s, &o->undef, &o->fwd); }
	o->rb = g_rb;
	o->mod = g_mod;
}

/* object mode: an 8-bit field holding a relocatable value */
static void emit_rel8(const Opnd *o)
{
	add_reloc(o->mod == MOD_LO ? R_LO : o->mod == MOD_HI ? R_HI : R_ABS8, o->rb, o->v);
	emit(0);
}

static void emit_rel16(const Opnd *o)
{
	if (o->mod)
		error("LOW/HIGH of a relocatable value cannot fill a 16-bit field");
	add_reloc(R_ABS16, o->rb, o->v);
	emit(0);
	emit(0);
}

static int kmatch(int k, const Opnd *o)
{
	switch (k) {
	case K_NONE: return o->t == O_NONE;
	case K_A: return o->t == O_A;
	case K_AB: return o->t == O_AB;
	case K_C: return o->t == O_C;
	case K_DPTR: return o->t == O_DPTR;
	case K_ATDPTR: return o->t == O_ATDPTR;
	case K_ATADPTR: return o->t == O_ATADPTR;
	case K_ATAPC: return o->t == O_ATAPC;
	case K_RN: return o->t == O_RN;
	case K_ATRI: return o->t == O_ATRI;
	case K_IMM: case K_IMM16: return o->t == O_IMM;
	case K_NBIT: return o->t == O_NBIT;
	default: return o->t == O_EXPR;
	}
}

static int ksize(int k)
{
	switch (k) {
	case K_IMM: case K_DIR: case K_BIT: case K_NBIT: case K_REL: case K_A11: return 1;
	case K_IMM16: case K_A16: return 2;
	default: return 0;
	}
}

static long chk8(const Opnd *o, const char *what)
{
	long v = o->v;
	if (final_pass && !o->undef && !o->rb && !((v >= -256 && v <= 255) || (v >= 0xFF00 && v <= 0xFFFF)))
		error("%s value 0x%lX out of range", what, v);
	return v & 0xFF;
}

static long chkaddr(const Opnd *o, const char *what)
{
	long v = o->v;
	if (final_pass && !o->undef && !o->rb && (v < 0 || v > 255))
		error("%s address 0x%lX out of range", what, v);
	return v & 0xFF;
}

static void encode(const Ins *in, Opnd *ops, int nops)
{
	int i, len = 1;
	long opc = in->opc;
	long end;
	(void)nops;
	for (i = 0; i < 3; i++)
		len += ksize(in->k[i]);
	end = loc() + len;
	for (i = 0; i < 3; i++)
		if (in->k[i] == K_RN || in->k[i] == K_ATRI)
			opc += ops[i].reg;
	if (in->k[0] == K_A11 && objmode && (ops[0].rb || area_rb(cur_area))) {
		if (ops[0].mod)
			error("LOW/HIGH is not a valid %s target", in->mn);
		add_reloc(R_A11, ops[0].rb, ops[0].v);
		emit(opc);
		emit(0);
		return;
	}
	if (in->k[0] == K_A11) {
		long t = ops[0].v;
		if (final_pass && !ops[0].undef && (t & 0xF800) != (end & 0xF800))
			error("%s target 0x%04lX is not in the same 2K page as 0x%04lX", in->mn, t & 0xFFFF, end);
		emit(opc | ((t >> 3) & 0xE0));
		emit(t & 0xFF);
		return;
	}
	emit(opc);
	if (in->opc == 0x85) { /* MOV dir,dir: source first */
		long d = chkaddr(&ops[0], "direct"), s = chkaddr(&ops[1], "direct");
		if (ops[1].rb)
			emit_rel8(&ops[1]);
		else
			emit(s);
		if (ops[0].rb)
			emit_rel8(&ops[0]);
		else
			emit(d);
		return;
	}
	for (i = 0; i < 3; i++) {
		Opnd *o = &ops[i];
		if (o->rb && in->k[i] != K_REL) {
			if (ksize(in->k[i]) == 2)
				emit_rel16(o);
			else if (ksize(in->k[i]) == 1)
				emit_rel8(o);
			continue;
		}
		switch (in->k[i]) {
		case K_IMM: emit(chk8(o, "immediate")); break;
		case K_IMM16:
			if (final_pass && !o->undef && (o->v < -32768 || o->v > 0xFFFF))
				error("immediate value 0x%lX out of 16-bit range", o->v);
			emit((o->v >> 8) & 0xFF);
			emit(o->v & 0xFF);
			break;
		case K_DIR: emit(chkaddr(o, "direct")); break;
		case K_BIT: case K_NBIT: emit(chkaddr(o, "bit")); break;
		case K_A16:
			if (final_pass && !o->undef && (o->v < 0 || o->v > 0xFFFF))
				error("address 0x%lX out of range", o->v);
			emit((o->v >> 8) & 0xFF);
			emit(o->v & 0xFF);
			break;
		case K_REL: {
			long d = o->v - end;
			if (objmode && (o->rb != area_rb(cur_area) || o->mod))
				error("relative jump target must be in the same segment (%s)",
				      o->rb >= RB_EXT ? "external symbol" : "other segment");
			if (final_pass && !o->undef && (d < -128 || d > 127))
				error("relative jump target 0x%04lX out of range (offset %ld)", o->v, d);
			emit(d & 0xFF);
			break;
		}
		default: break;
		}
	}
}

static void instruction(const char *mn, char *opstr)
{
	char *strs[4];
	Opnd ops[3];
	int n, i;
	memset(ops, 0, sizeof ops);
	n = split_ops(opstr, strs, 4);
	if (n > 3)
		error("too many operands for %s", mn);
	for (i = 0; i < n; i++) {
		if (!*strs[i])
			error("empty operand");
		parse_operand(strs[i], &ops[i]);
	}
	if (ieq(mn, "JMP") || ieq(mn, "CALL")) {
		int isjmp = ieq(mn, "JMP");
		long t, here = loc();
		const char *tgt;
		if (n != 1)
			error("%s needs one operand", mn);
		if (isjmp && ops[0].t == O_ATADPTR) {
			emit(0x73);
			return;
		}
		if (ops[0].t != O_EXPR)
			error("bad operand for %s", mn);
		t = ops[0].v;
		if (ops[0].fwd || ops[0].undef)
			tgt = isjmp ? "LJMP" : "LCALL";
		else if (objmode && (ops[0].rb || area_rb(cur_area))) {
			/* placement unknown: only a same-segment SJMP is safe */
			if (isjmp && ops[0].rb == area_rb(cur_area) && t - (here + 2) >= -128 && t - (here + 2) <= 127)
				tgt = "SJMP";
			else
				tgt = isjmp ? "LJMP" : "LCALL";
		}
		else if (isjmp && t - (here + 2) >= -128 && t - (here + 2) <= 127)
			tgt = "SJMP";
		else if (((here + 2) & 0xF800) == (t & 0xF800))
			tgt = isjmp ? "AJMP" : "ACALL";
		else
			tgt = isjmp ? "LJMP" : "LCALL";
		for (i = 0; itab[i].mn; i++)
			if (!strcmp(itab[i].mn, tgt)) {
				encode(&itab[i], ops, 1);
				return;
			}
	}
	for (i = 0; itab[i].mn; i++) {
		const Ins *in = &itab[i];
		int j, ok = 1;
		if (!ieq(in->mn, mn))
			continue;
		for (j = 0; j < 3; j++)
			if (!kmatch(in->k[j], &ops[j]))
				ok = 0;
		if (ok) {
			encode(in, ops, n);
			return;
		}
	}
	error("invalid operand combination for %s", mn);
}

/* ------------------------------------------------------ statements */

static int ended;
static FILE *lst;
static int lst_on = 1;
static long lst_equ;
static int lst_has_equ;

static void do_include(const char *name, int mcu_ok)
{
	char found[1024];
	FILE *fp = open_include(name, found, sizeof found);
	if (!fp) {
		/* a vendor MCU/SFR definition file that is not available: use the
		 * built-in 8051/8052 register set instead */
		if (mcu_ok) {
			warn("include file '%s' not found; using the built-in 8052 SFR set", name);
			predef_on = 1;
			return;
		}
		error("cannot open include file '%s'", name);
	}
	push_file(fp, found);
}

static void controls(const char *p)
{
	while (*(p = skipws(p))) {
		char w[64], arg[512];
		size_t i = 0;
		if (*p == '$') {
			p++;
			continue;
		}
		while (is_idc((unsigned char)*p) && i < sizeof w - 1)
			w[i++] = (char)toupper((unsigned char)*p++);
		w[i] = 0;
		if (!i) {
			p++;
			continue;
		}
		arg[0] = 0;
		p = skipws(p);
		if (*p == '(') {
			const char *s = ++p;
			int d = 1;
			while (*p && d) {
				if (*p == '(')
					d++;
				else if (*p == ')')
					d--;
				if (d)
					p++;
			}
			snprintf(arg, sizeof arg, "%.*s", (int)(p - s), s);
			if (*p)
				p++;
		}
		if (!strcmp(w, "INCLUDE") || !strcmp(w, "IC")) {
			char *a = arg;
			while (isspace((unsigned char)*a))
				a++;
			rtrim(a);
			if (!*a)
				error("$INCLUDE needs a file name");
			do_include(a, 1);
		} else if (!strcmp(w, "NOMOD51") || !strcmp(w, "NOMOD") || !strcmp(w, "NOMO"))
			predef_on = 0;
		else if (!strncmp(w, "MOD", 3))
			predef_on = 1;
		else if (!strcmp(w, "NOLIST") || !strcmp(w, "NOLI"))
			lst_on = 0;
		else if (!strcmp(w, "LIST") || !strcmp(w, "LI"))
			lst_on = 1;
		/* other controls (TITLE, PAGELENGTH, NOPAGING, DEBUG, XREF, SYMBOLS,
		 * EJECT, GEN, NOGEN, DATE, ...) only affect listings: accepted */
	}
}

static void set_area_kw(const char *kw, const char *ops)
{
	static const struct { const char *kw; int sp; } segs[] = {
		{ "CSEG", SP_CODE }, { "DSEG", SP_DATA }, { "ISEG", SP_IDATA }, { "BSEG", SP_BIT }, { "XSEG", SP_XDATA },
	};
	int i;
	for (i = 0; i < 5; i++)
		if (ieq(kw, segs[i].kw)) {
			const char *p = skipws(ops);
			cur_area = area_find(segs[i].kw, 1, 1, segs[i].sp);
			if (*p) {
				if (!word_at(p, "AT"))
					error("expected AT after %s", kw);
				areas[cur_area].pc = eval(p + 2, NULL, NULL);
			}
			return;
		}
}

static int space_of_area(const char *name)
{
	static const char *data[] = { "DSEG", "OSEG", "ISEG", "SSEG", "BSEG", "XSEG", "PSEG", "XISEG", "XABS",
	                              "IABS", "DABS", "BIT_BANK", NULL };
	int i;
	if (!strncasecmp_portable(name, "REG_BANK", 8))
		return SP_DATA;
	for (i = 0; data[i]; i++)
		if (ieq(name, data[i]))
			return ieq(name, "BSEG") || ieq(name, "BIT_BANK") ? SP_BIT
			     : ieq(name, "XSEG") || ieq(name, "PSEG") || ieq(name, "XISEG") || ieq(name, "XABS") ? SP_XDATA
			     : ieq(name, "ISEG") || ieq(name, "IABS") ? SP_IDATA : SP_DATA;
	return SP_CODE;
}

static void data_bytes(char *ops, int words)
{
	char *items[1100];
	int n = split_ops(ops, items, 1100), i;
	if (!n)
		error("missing operand");
	for (i = 0; i < n; i++) {
		char *it = items[i];
		if (!*it)
			error("empty operand");
		if (!words && (*it == '\'' || *it == '"') && !(dialect == D_SDAS && *it == '\'')) {
			const char *e = quote_end(it);
			if (e && !*skipws(e + 1)) {
				const char *p;
				for (p = it + 1; p < e; p++) {
					if (*p == *it)
						p++;
					emit((unsigned char)*p);
				}
				continue;
			}
		}
		{
			int u;
			long v = eval(it, &u, NULL);
			if (g_rb) {
				Opnd o;
				memset(&o, 0, sizeof o);
				o.v = v;
				o.rb = g_rb;
				o.mod = g_mod;
				if (words)
					emit_rel16(&o);
				else
					emit_rel8(&o);
				continue;
			}
			if (words) {
				emit((v >> 8) & 0xFF);
				emit(v & 0xFF);
			} else {
				Opnd o;
				memset(&o, 0, sizeof o);
				o.v = v;
				o.undef = u;
				emit(chk8(&o, "byte"));
			}
		}
	}
}

/* .ascii /text/ with any delimiter */
static void ascii(const char *p, int mode)
{
	p = skipws(p);
	while (*p) {
		char d = *p++;
		const char *e = strchr(p, d);
		if (!e)
			error("unterminated string");
		while (p < e) {
			int c = (unsigned char)*p++;
			if (mode == 2 && p == e)
				c |= 0x80;
			emit(c);
		}
		p = skipws(e + 1);
		if (*p == ',')
			p = skipws(p + 1);
	}
	if (mode == 1)
		emit(0);
}

static void reserve(const char *ops, long unit)
{
	int u;
	long v = eval(ops, &u, NULL);
	if (u) {
		if (final_pass)
			error("DS size must be defined");
		v = 0;
	}
	if (v < 0)
		error("negative size");
	advance(v * unit);
}

static int cond_keyword(const char *w)
{
	static const char *k[] = { "IF", "IFDEF", "IFNDEF", "IFN", "ELSE", "ELSEIF", "ENDIF", ".IF", ".IFDEF",
	                           ".IFNDEF", ".ELSE", ".ENDIF", ".IFF", ".IFT", ".IFNE", ".IFEQ", NULL };
	int i;
	for (i = 0; k[i]; i++)
		if (ieq(w, k[i]))
			return 1;
	return 0;
}

static void conditional(const char *w, const char *ops)
{
	char u[16];
	size_t i;
	for (i = 0; w[i] && i < sizeof u - 1; i++)
		u[i] = (char)toupper((unsigned char)(w[i] == '.' && i == 0 ? '.' : w[i]));
	u[i] = 0;
	{
		const char *x = u[0] == '.' ? u + 1 : u;
		if (!strcmp(x, "ENDIF")) {
			if (!nifs)
				error("ENDIF without IF");
			nifs--;
			return;
		}
		if (!strcmp(x, "ELSE")) {
			IfEnt *e;
			if (!nifs)
				error("ELSE without IF");
			e = &ifs[nifs - 1];
			if (e->else_seen)
				error("second ELSE for one IF");
			e->else_seen = 1;
			e->active = e->parent && !e->done;
			e->done = 1;
			return;
		}
		if (!strcmp(x, "ELSEIF")) {
			IfEnt *e;
			if (!nifs)
				error("ELSEIF without IF");
			e = &ifs[nifs - 1];
			if (e->parent && !e->done) {
				e->active = eval(ops, NULL, NULL) != 0;
				e->done = e->active;
			} else
				e->active = 0;
			return;
		}
		/* an IF of some kind */
		{
			IfEnt e;
			int v = 0;
			memset(&e, 0, sizeof e);
			e.parent = (char)if_active();
			e.file = cur_file;
			e.line = cur_line;
			if (nifs >= MAXDEPTH)
				error("IF nested too deeply");
			if (e.parent) {
				if (!strcmp(x, "IFDEF") || !strcmp(x, "IFNDEF")) {
					char nm[128];
					const char *p = skipws(ops);
					size_t l = 0;
					while (is_idc((unsigned char)p[l]) || p[l] == '$')
						l++;
					snprintf(nm, sizeof nm, "%.*s", (int)l, p);
					{
						char kb[160];
						Sym *s = find(symtab, symkey(nm, kb, sizeof kb), case_fold());
						int d = (s && s->pass_def == pass) || (predef_on && find(predef, nm, 1)) ||
						        find_macro(nm);
						v = !strcmp(x, "IFDEF") ? d : !d;
					}
				} else {
					int u, f;
					long r = eval(ops, &u, &f);
					if (f) {
						nifs++; /* keep nesting sane after the error */
						ifs[nifs - 1] = e;
						error("IF expression must be defined before use");
					}
					v = (!strcmp(x, "IFN") || !strcmp(x, "IFF") || !strcmp(x, "IFEQ")) ? r == 0 : r != 0;
				}
			}
			e.active = (char)(e.parent && v);
			e.done = e.active || !e.parent;
			ifs[nifs++] = e;
		}
	}
}

static void define_name(const char *name, const char *dir, char *ops)
{
	int kind = S_NUM;
	long v;
	if (ieq(dir, "SET") || !strcmp(dir, "="))
		kind = S_SET;
	else if (ieq(dir, "DATA") || ieq(dir, "REG"))
		kind = S_DATA;
	else if (ieq(dir, "IDATA"))
		kind = S_IDATA;
	else if (ieq(dir, "XDATA"))
		kind = S_XDATA;
	else if (ieq(dir, "BIT"))
		kind = S_BIT;
	else if (ieq(dir, "CODE"))
		kind = S_CODE;
	if (!*skipws(ops))
		error("%s needs a value", dir);
	{
		Opnd o;
		char tmp[MAXLINE];
		snprintf(tmp, sizeof tmp, "%s", ops);
		rtrim(tmp);
		parse_operand(skipws(tmp), &o);
		if (o.t == O_RN && (ieq(dir, "EQU") || ieq(dir, "SET")))
			error("register aliases with %s are not supported", dir);
		if (o.t != O_EXPR)
			error("bad value for %s", dir);
		v = o.v;
		if (o.mod)
			error("LOW/HIGH of a relocatable value cannot be given a name");
		g_def_rb = o.rb;
		if (final_pass && !o.undef && !o.rb) {
			if ((kind == S_DATA || kind == S_IDATA || kind == S_BIT) && (v < 0 || v > 255))
				error("%s value 0x%lX out of range", dir, v);
			if ((kind == S_XDATA || kind == S_CODE) && (v < 0 || v > 0xFFFF))
				error("%s value 0x%lX out of range", dir, v);
		}
	}
	define(name, v, kind);
	lst_equ = v;
	lst_has_equ = 1;
}

static void start_macro_like(int type, const char *name, char *ops, const char *rawops)
{
	char *args[MAXARGS], *names[MAXARGS];
	int n = 0, i;
	if (type == M_MACRO) {
		Macro *m = xmalloc(sizeof *m);
		memset(m, 0, sizeof *m);
		m->name = xstrdup(name);
		if (*skipws(ops)) {
			char *ps[MAXARGS];
			int c = split_ops(ops, ps, MAXARGS);
			m->params = xmalloc(sizeof(char *) * (c ? c : 1));
			for (i = 0; i < c; i++)
				m->params[i] = xstrdup(ps[i]);
			m->np = c;
		}
		m->body = collect_body(&m->nb, "MACRO");
		m->next = macros;
		macros = m;
		return;
	}
	{
		BLine *body;
		int nb;
		BLine *lines = NULL;
		int nl = 0, cap = 0;
		char ctx[200];
		if (type == M_REPT) {
			long cnt = eval(ops, NULL, NULL);
			body = collect_body(&nb, "REPT");
			if (cnt < 0)
				cnt = 0;
			for (i = 0; i < cnt; i++)
				expand_into(&lines, &nl, &cap, body, nb, NULL, NULL, 0, 0);
			snprintf(ctx, sizeof ctx, "in REPT at %s:%d", cur_file, cur_line);
		} else {
			/* IRP name,<list>  /  IRPC name,chars */
			const char *p = skipws(rawops);
			char pname[128];
			size_t l = 0;
			const char *sf = cur_file;
			int sline = cur_line;
			while (is_idc((unsigned char)p[l]))
				l++;
			if (!l)
				error("%s needs a parameter name", type == M_IRP ? "IRP" : "IRPC");
			snprintf(pname, sizeof pname, "%.*s", (int)l, p);
			p = skipws(p + l);
			if (*p != ',')
				error("expected ',' after the %s parameter", type == M_IRP ? "IRP" : "IRPC");
			n = parse_args(p + 1, args, MAXARGS);
			body = collect_body(&nb, type == M_IRP ? "IRP" : "IRPC");
			names[0] = pname;
			if (type == M_IRP) {
				char *items[MAXARGS];
				int ni = n ? parse_args(args[0], items, MAXARGS) : 0;
				for (i = 0; i < ni; i++) {
					expand_into(&lines, &nl, &cap, body, nb, names, &items[i], 1, 1);
					free(items[i]);
				}
			} else {
				const char *s = n ? args[0] : "";
				for (; *s; s++) {
					char one[2] = { *s, 0 }, *vp = one;
					expand_into(&lines, &nl, &cap, body, nb, names, &vp, 1, 1);
				}
			}
			for (i = 0; i < n; i++)
				free(args[i]);
			snprintf(ctx, sizeof ctx, "in %s at %s:%d", type == M_IRP ? "IRP" : "IRPC", sf, sline);
		}
		for (i = 0; i < nb; i++)
			free(body[i].text);
		free(body);
		push_expansion(lines, nl, ctx, 1);
	}
	(void)names;
}

static void call_macro(Macro *m, const char *rawargs)
{
	char *args[MAXARGS];
	char *vals[MAXARGS];
	int n = parse_args(rawargs, args, MAXARGS), i;
	BLine *lines = NULL;
	int nl = 0, cap = 0;
	char ctx[200];
	if (n > m->np) {
		for (i = 0; i < n; i++)
			free(args[i]);
		error("too many macro arguments for %s (%d given, %d declared)", m->name, n, m->np);
	}
	for (i = 0; i < m->np; i++)
		vals[i] = i < n ? args[i] : (char *)"";
	expand_into(&lines, &nl, &cap, m->body, m->nb, m->params, vals, m->np, 1);
	for (i = 0; i < n; i++)
		free(args[i]);
	snprintf(ctx, sizeof ctx, "in macro %s called at %s:%d", m->name, cur_file, cur_line);
	push_expansion(lines, nl, ctx, 1);
}

static void exitm(void)
{
	while (nframes && frames[nframes - 1].kind == FR_EXP) {
		int was = frames[nframes - 1].is_macro;
		nifs = frames[nframes - 1].ifbase;
		pop_frame();
		if (was)
			return;
	}
	error("EXITM outside of a macro");
}

/* get an identifier-ish word (with leading '.' for sdas directives, n$ locals) */
static const char *get_word(const char *p, char *w, size_t n)
{
	size_t i = 0;
	if (*p == '.' && is_id1((unsigned char)p[1]))
		w[i++] = *p++;
	if (isdigit((unsigned char)*p)) {
		const char *s = p;
		while (isdigit((unsigned char)*s))
			s++;
		if (*s == '$') {
			while (p <= s && i < n - 1)
				w[i++] = *p++;
			w[i] = 0;
			return p;
		}
		w[0] = 0;
		return p - i;
	}
	while (is_idc((unsigned char)*p) && i < n - 1)
		w[i++] = *p++;
	w[i] = 0;
	return p;
}

static int is_name_directive(const char *w)
{
	static const char *k[] = { "EQU", "SET", "DATA", "IDATA", "XDATA", "BIT", "CODE", "REG", "MACRO", "SEGMENT", NULL };
	int i;
	for (i = 0; k[i]; i++)
		if (ieq(w, k[i]))
			return 1;
	return 0;
}

/* ------------------------------------------- relocatable declarations */

static char module_name[128];
static int using_mask;

static int space_kind(int sp)
{
	return sp == SP_CODE ? S_CODE : sp == SP_BIT ? S_BIT : sp == SP_XDATA ? S_XDATA : sp == SP_IDATA ? S_IDATA
	     : S_DATA;
}

static int space_word(const char *w)
{
	if (ieq(w, "CODE")) return SP_CODE;
	if (ieq(w, "DATA")) return SP_DATA;
	if (ieq(w, "IDATA")) return SP_IDATA;
	if (ieq(w, "XDATA")) return SP_XDATA;
	if (ieq(w, "BIT")) return SP_BIT;
	return -1;
}

/* NAME SEGMENT type [relocation] */
static void segment_decl(const char *name, const char *ops)
{
	char w[64];
	const char *p;
	int sp, a, al = AL_UNIT;
	if (!objmode)
		error("SEGMENT needs a linker: assemble with -c to make a relocatable object");
	p = get_word(skipws(ops), w, sizeof w);
	sp = space_word(w);
	if (sp < 0)
		error("SEGMENT type must be CODE, XDATA, DATA, IDATA or BIT");
	p = get_word(skipws(p), w, sizeof w);
	if (w[0]) {
		if (ieq(w, "PAGE")) al = AL_PAGE;
		else if (ieq(w, "INPAGE")) al = AL_INPAGE;
		else if (ieq(w, "INBLOCK")) al = AL_INBLOCK;
		else if (ieq(w, "BITADDRESSABLE")) al = AL_BITADDR;
		else if (ieq(w, "UNIT") || ieq(w, "OVERLAYABLE")) al = AL_UNIT;
		else
			error("unknown segment relocation type '%s'", w);
		if (*skipws(p))
			error("unexpected '%s' after segment relocation type", skipws(p));
	}
	if (al == AL_BITADDR && sp != SP_DATA)
		error("BITADDRESSABLE is only valid for DATA segments");
	a = area_find(name, 0, 0, 0);
	if (a >= 0 && (areas[a].abs || areas[a].space != sp || areas[a].align != al) && pass == 1)
		error("segment '%s' is already declared differently", name);
	if (a < 0) {
		a = area_find(name, 1, 0, sp);
		areas[a].align = al;
	}
	/* the segment name is a symbol for the segment's start */
	g_def_rb = area_rb(a);
	define(name, 0, space_kind(sp));
}

/* PUBLIC a, b / .globl a, b (how: 1 public, 2 globl) */
static void declare_names(char *ops, int how, int kind)
{
	char *items[MAXARGS];
	int n = split_ops(ops, items, MAXARGS), i;
	if (!n)
		error("missing symbol name");
	for (i = 0; i < n; i++) {
		char nm[128];
		const char *r = get_word(items[i], nm, sizeof nm);
		Glob *g;
		if (!nm[0] || *skipws(r))
			error("bad symbol name '%s'", items[i]);
		g = glob_add(nm);
		if (how == 1)
			g->is_pub = 1;
		else if (how == 2)
			g->is_globl = 1;
		else {
			g->is_ext = 1;
			g->kind = kind;
		}
	}
}

/* EXTRN CODE (a, b), DATA (c), NUMBER (d) */
static void extrn(const char *ops)
{
	const char *p = skipws(ops);
	while (*p) {
		char w[64], list[MAXLINE];
		const char *e;
		int kind = S_NUM, sp;
		p = get_word(p, w, sizeof w);
		p = skipws(p);
		if (*p != '(') { /* plain list without a type */
			snprintf(list, sizeof list, "%s", ops);
			declare_names(list, 3, S_NUM);
			return;
		}
		sp = space_word(w);
		if (sp >= 0)
			kind = space_kind(sp);
		else if (!ieq(w, "NUMBER"))
			error("EXTRN type must be CODE, XDATA, DATA, IDATA, BIT or NUMBER");
		e = strchr(p, ')');
		if (!e)
			error("missing ')' in EXTRN");
		snprintf(list, sizeof list, "%.*s", (int)(e - p - 1), p + 1);
		declare_names(list, 3, kind);
		p = skipws(e + 1);
		if (*p == ',')
			p = skipws(p + 1);
		else if (*p)
			error("unexpected '%s' in EXTRN", p);
	}
}

static void label(const char *name)
{
	int kind = areas[cur_area].space == SP_CODE ? S_LABEL
	         : areas[cur_area].space == SP_BIT ? S_BIT
	         : areas[cur_area].space == SP_XDATA ? S_XDATA
	         : areas[cur_area].space == SP_IDATA ? S_IDATA : S_DATA;
	if (!is_local_name(name))
		local_scope++;
	g_def_rb = area_rb(cur_area);
	define(name, loc(), kind);
}

static void statement(const char *raw)
{
	char s[MAXLINE], w[128], w2[128];
	const char *p, *q;
	char *ops;
	snprintf(s, sizeof s, "%s", raw);
	strip_comment(s);
	p = skipws(s);
	line_pc = loc();
	g_def_rb = 0;

	if (!if_active()) {
		/* only conditionals matter while skipping */
		q = get_word(p, w, sizeof w);
		if (*q == ':') {
			q++;
			if (*q == ':')
				q++;
			q = get_word(skipws(q), w, sizeof w);
		}
		if (cond_keyword(w))
			conditional(w, skipws(q));
		return;
	}
	if (!*p)
		return;
	if (*p == '$' && isalpha((unsigned char)p[1])) {
		controls(p + 1);
		return;
	}
	if (*p == '#' && dialect != D_SDAS)
		error("unexpected '#'");

	q = get_word(p, w, sizeof w);
	if (!w[0])
		error("syntax error at '%s'", p);
	/* labels */
	if (*q == ':' && q[1] != '=') {
		q++;
		if (*q == ':') {
			q++;
			if (objmode) /* sdas name:: is a global label */
				glob_add(w)->is_globl = 1;
		}
		label(w);
		p = skipws(q);
		line_pc = loc();
		if (!*p)
			return;
		q = get_word(p, w, sizeof w);
		if (!w[0])
			error("syntax error at '%s'", p);
	}
	q = skipws(q);
	/* NAME EQU value, NAME MACRO params */
	{
		const char *r = get_word(q, w2, sizeof w2);
		if (w[0] != '.' && w2[0] && is_name_directive(w2) && (!*r || isspace((unsigned char)*r)) && !is_mnemonic(w) &&
		    !ieq(w, "EXTRN") && !ieq(w, "EXTERN")) {
			ops = (char *)skipws(r);
			if (ieq(w2, "MACRO")) {
				start_macro_like(M_MACRO, w, ops, ops);
				return;
			}
			if (ieq(w2, "SEGMENT")) {
				segment_decl(w, ops);
				return;
			}
			define_name(w, w2, ops);
			return;
		}
	}
	/* sdas: name = value, name == value, name =: value */
	if (*q == '=') {
		int kind = S_SET;
		q++;
		if (*q == '=' || *q == ':')
			q++, kind = S_NUM;
		{
			int u;
			long v = eval(q, &u, NULL);
			if (g_mod)
				error("LOW/HIGH of a relocatable value cannot be given a name");
			g_def_rb = g_rb;
			define(w, v, kind);
			lst_equ = v;
			lst_has_equ = 1;
		}
		return;
	}
	ops = (char *)q;

	if (cond_keyword(w)) {
		conditional(w, ops);
		return;
	}
	{
		Macro *m = find_macro(w);
		if (m) {
			/* arguments from the raw text: ';' inside <...> is literal */
			const char *rp = skipws(raw);
			const char *rq;
			char ww[128];
			rq = get_word(rp, ww, sizeof ww);
			if (*rq == ':') {
				rq++;
				if (*rq == ':')
					rq++;
				rq = get_word(skipws(rq), ww, sizeof ww);
			}
			call_macro(m, rq);
			return;
		}
	}
	if (is_mnemonic(w)) {
		instruction(w, ops);
		return;
	}
	{
		const char *d = w[0] == '.' ? w + 1 : w;
		int dot = w[0] == '.';
		if (ieq(d, "ORG")) {
			int u;
			long v = eval(ops, &u, NULL);
			if (u && final_pass)
				error("ORG value must be defined");
			if (v < 0 || v > 0xFFFF)
				error("ORG address 0x%lX out of range", v);
			areas[cur_area].pc = v - (areas[cur_area].abs ? 0 : 0);
			if (areas[cur_area].pc > areas[cur_area].hi)
				areas[cur_area].hi = areas[cur_area].pc;
			line_pc = loc();
		} else if (ieq(d, "END")) {
			ended = 1;
		} else if (ieq(d, "DB") || ieq(d, "BYTE") || ieq(d, "FCB")) {
			data_bytes(ops, 0);
		} else if (ieq(d, "DW") || ieq(d, "WORD") || ieq(d, "FDB")) {
			data_bytes(ops, 1);
		} else if (ieq(d, "DS") || ieq(d, "BLKB") || ieq(d, "RMB")) {
			reserve(ops, 1);
		} else if (ieq(d, "BLKW")) {
			reserve(ops, 2);
		} else if (ieq(d, "DBIT")) {
			reserve(ops, 1);
		} else if (dot && ieq(d, "ASCII")) {
			ascii(ops, 0);
		} else if (dot && ieq(d, "ASCIZ")) {
			ascii(ops, 1);
		} else if (dot && ieq(d, "ASCIS")) {
			ascii(ops, 2);
		} else if (ieq(d, "REPT")) {
			start_macro_like(M_REPT, NULL, ops, ops);
		} else if (ieq(d, "IRP") || ieq(d, "IRPC")) {
			/* raw operands: ';' inside <...> is literal */
			const char *rp = skipws(raw), *rq;
			char ww[128];
			rq = get_word(rp, ww, sizeof ww);
			if (*rq == ':') {
				rq++;
				if (*rq == ':')
					rq++;
				rq = get_word(skipws(rq), ww, sizeof ww);
			}
			start_macro_like(ieq(d, "IRP") ? M_IRP : M_IRPC, NULL, ops, rq);
		} else if (ieq(d, "EXITM")) {
			exitm();
		} else if (ieq(d, "ENDM")) {
			error("ENDM without MACRO, REPT, IRP or IRPC");
		} else if (ieq(d, "CSEG") || ieq(d, "DSEG") || ieq(d, "ISEG") || ieq(d, "BSEG") || ieq(d, "XSEG")) {
			set_area_kw(d, ops);
			line_pc = loc();
		} else if (ieq(d, "USING")) {
			long b = eval(ops, NULL, NULL);
			int i;
			char nm[16];
			if (b < 0 || b > 3)
				error("USING needs a register bank 0..3");
			using_mask |= 1 << b;
			for (i = 0; i < 8; i++) {
				snprintf(nm, sizeof nm, "AR%d", i);
				define(nm, b * 8 + i, S_SET);
			}
		} else if (ieq(d, "INCLUDE")) {
			char nm[1024];
			const char *a = skipws(ops);
			size_t l;
			if (*a == '"' || *a == '<' || *a == '(') {
				char c = *a == '"' ? '"' : *a == '<' ? '>' : ')';
				const char *e = strchr(a + 1, c);
				if (!e)
					error("bad include file name");
				l = (size_t)(e - a - 1);
				a++;
			} else
				l = strlen(a);
			snprintf(nm, sizeof nm, "%.*s", (int)l, a);
			do_include(nm, 0);
		} else if (dot && ieq(d, "AREA")) {
			char nm[64];
			const char *r = get_word(skipws(ops), nm, sizeof nm);
			int abs = 0, sp = space_of_area(nm), pag = 0;
			if (!nm[0])
				error(".area needs a name");
			{
				const char *x = r;
				while (*x) {
					if (word_at(x, "ABS"))
						abs = 1;
					if (word_at(x, "PAG"))
						pag = 1;
					if (*x == '(' || *x == ',' || isspace((unsigned char)*x)) {
						char sw[16];
						get_word(skipws(x + 1), sw, sizeof sw);
						if (space_word(sw) >= 0)
							sp = space_word(sw);
					}
					x++;
				}
			}
			cur_area = area_find(nm, 1, abs, sp);
			if (abs)
				areas[cur_area].abs = 1;
			else if (objmode && !areas[cur_area].decl)
				areas[cur_area].abs = 0; /* the default CSEG becomes relocatable */
			areas[cur_area].decl = 1;
			if (pag)
				areas[cur_area].align = AL_PAGE;
			line_pc = loc();
		} else if (dot && ieq(d, "EQU")) {
			char *pr[2];
			if (split_ops(ops, pr, 2) != 2)
				error(".equ needs a name and a value");
			define_name(pr[0], "EQU", pr[1]);
		} else if (dot && (ieq(d, "EVEN") || ieq(d, "ODD"))) {
			if ((loc() & 1) != (ieq(d, "ODD") ? 1 : 0))
				advance(1);
		} else if (dot && ieq(d, "BNDRY")) {
			long b = eval(ops, NULL, NULL);
			if (b > 0 && loc() % b)
				advance(b - loc() % b);
		} else if (objmode && (ieq(d, "NAME") || (dot && ieq(d, "MODULE")))) {
			char nm[128];
			get_word(skipws(ops), nm, sizeof nm);
			if (!nm[0])
				error("%s needs a module name", d);
			snprintf(module_name, sizeof module_name, "%s", nm);
		} else if (objmode && (ieq(d, "PUBLIC") || ieq(d, "GLOBL") || ieq(d, "GLOBAL"))) {
			declare_names(ops, ieq(d, "PUBLIC") ? 1 : 2, S_NUM);
		} else if (objmode && (ieq(d, "EXTRN") || ieq(d, "EXTERN"))) {
			extrn(ops);
		} else if (objmode && ieq(d, "RSEG")) {
			char nm[128];
			int a;
			get_word(skipws(ops), nm, sizeof nm);
			a = nm[0] ? area_find(nm, 0, 0, 0) : -1;
			if (a < 0 || areas[a].abs)
				error("RSEG needs a segment declared with SEGMENT");
			cur_area = a;
			line_pc = loc();
		} else if (ieq(d, "NAME") || ieq(d, "PUBLIC") || ieq(d, "GLOBL") || ieq(d, "MODULE") ||
		           ieq(d, "OPTSDCC") || ieq(d, "TITLE") || ieq(d, "SBTTL") || ieq(d, "LIST") ||
		           ieq(d, "NLIST") || ieq(d, "PAGE") || ieq(d, "GLOBAL")) {
			/* accepted, no effect on an absolute image */
		} else if (ieq(d, "EXTRN") || ieq(d, "EXTERN") || ieq(d, "RSEG") || ieq(d, "SEGMENT")) {
			error("%s needs a linker: assemble with -c to make a relocatable object", d);
		} else if (ieq(d, "LOCAL")) {
			error("LOCAL outside of a macro");
		} else {
			error("unknown instruction or directive '%s'", w);
		}
	}
}

/* ------------------------------------------------------------ listing */

static void list_line(const char *src, int had_error)
{
	int i, j;
	char obj[16 * 3 + 1];
	if (!lst || !final_pass || !lst_on)
		return;
	if (lst_has_equ) {
		fprintf(lst, "     =%04lX        %5d%c %s\n", lst_equ & 0xFFFF, cur_line, line_expanded ? '+' : ' ', src);
	} else {
		for (i = 0; i == 0 || i < nlbytes; i += 4) {
			obj[0] = 0;
			for (j = i; j < nlbytes && j < i + 4; j++)
				sprintf(obj + strlen(obj), "%02X ", lbytes[j]);
			if (i == 0) {
				if (nlbytes || src[0])
					fprintf(lst, "%04lX  %-12s %5d%c %s\n", (nlbytes ? laddr : line_pc) & 0xFFFF, obj, cur_line,
					        line_expanded ? '+' : ' ', src);
				else
					fprintf(lst, "      %-12s %5d%c\n", "", cur_line, line_expanded ? '+' : ' ');
			} else
				fprintf(lst, "%04lX  %-12s\n", (laddr + i) & 0xFFFF, obj);
		}
	}
	if (had_error)
		fprintf(lst, "%s\n", line_errmsg);
}

/* ------------------------------------------------------------- passes */

static const char *main_file;
static char **cmd_defs;
static int ncmd_defs;

static void run_pass(void)
{
	char buf[MAXLINE];
	FILE *fp;
	volatile int i;
	changed = 0;
	for (i = 0; i < nareas; i++)
		areas[i].pc = 0, areas[i].hi = 0;
	cur_area = area_find("CSEG", 1, 1, SP_CODE);
	nifs = 0;
	free_macros();
	local_ctr = 0;
	local_scope = 0;
	ended = 0;
	predef_on = 1;
	lst_on = 1;
	cur_file = main_file;
	cur_line = 0;
	for (i = 0; i < ncmd_defs; i++) {
		char nm[128];
		const char *eq = strchr(cmd_defs[i], '=');
		volatile long v = 1;
		snprintf(nm, sizeof nm, "%.*s", eq ? (int)(eq - cmd_defs[i]) : (int)strlen(cmd_defs[i]), cmd_defs[i]);
		in_line = 1;
		if (!setjmp(line_jb)) {
			if (eq)
				v = eval(eq + 1, NULL, NULL);
			define(nm, v, S_NUM);
		}
		in_line = 0;
	}
	fp = fopen(main_file, "r");
	if (!fp) {
		fprintf(stderr, "asm51: cannot open %s\n", main_file);
		exit(1);
	}
	push_file(fp, main_file);
	while (!ended && next_line(buf, sizeof buf)) {
		volatile int err = 0;
		nlbytes = 0;
		lst_has_equ = 0;
		laddr = loc();
		line_errmsg[0] = 0;
		line_pc = loc();
		in_line = 1;
		if (setjmp(line_jb))
			err = 1;
		else
			statement(buf);
		in_line = 0;
		list_line(buf, err || line_errmsg[0]);
	}
	while (nframes)
		pop_frame();
	if (nifs) {
		cur_file = ifs[nifs - 1].file;
		cur_line = ifs[nifs - 1].line;
		cur_ctx[0] = 0;
		fatal("missing ENDIF for this IF");
	}
}

static void layout_areas(void)
{
	long next[5] = { 0, 0, 0, 0, 0 };
	int i;
	for (i = 0; i < nareas; i++)
		if (!areas[i].abs) {
			areas[i].base = next[areas[i].space];
			next[areas[i].space] += areas[i].hi;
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

static int symcmp(const void *x, const void *y)
{
	const Sym *a = *(const Sym *const *)x, *b = *(const Sym *const *)y;
	return strcmp(a->name, b->name);
}

static void write_symbols(FILE *f)
{
	Sym **v;
	int n = 0, i, j;
	for (i = 0; i < HSIZE; i++) {
		Sym *s;
		for (s = symtab[i]; s; s = s->next)
			n++;
	}
	v = xmalloc(sizeof *v * (n ? n : 1));
	for (n = 0, i = 0; i < HSIZE; i++) {
		Sym *s;
		for (s = symtab[i]; s; s = s->next)
			if (s->pass_def > 0 && strncmp(s->name, "??", 2) && !strchr(s->name, '@'))
				v[n++] = s;
	}
	qsort(v, n, sizeof *v, symcmp);
	fprintf(f, "SYMBOL                           TYPE   VALUE\n");
	for (j = 0; j < n; j++)
		fprintf(f, "%-32s %-6s %04lX\n", v[j]->name, kindname[v[j]->kind], v[j]->val & 0xFFFF);
	free(v);
}

static const char *spname[] = { "CODE", "DATA", "IDATA", "BIT", "XDATA" };

static void put_name(FILE *f, const char *nm)
{
	for (; *nm; nm++)
		fputc(case_fold() ? toupper((unsigned char)*nm) : *nm, f);
}

static void put_target(FILE *f, int rb)
{
	if (rb == 0)
		fprintf(f, "A");
	else if (rb >= RB_EXT)
		fprintf(f, "E%d", rb - RB_EXT);
	else
		fprintf(f, "S%d", rb - 1);
}

/* object mode: check the PUBLIC/EXTRN declarations after the final pass */
static void check_globs(void)
{
	int i;
	for (i = 0; i < nglobs; i++) {
		Glob *g = &globs[i];
		Sym *s = find(symtab, g->name, case_fold());
		int def = s && s->pass_def > 0;
		cur_file = g->file;
		cur_line = g->line;
		cur_ctx[0] = 0;
		if (g->is_ext && def)
			error("'%s' is declared EXTRN and also defined here (at %s:%d)", g->name, s->file, s->line);
		else if (g->is_pub && !def)
			error("PUBLIC symbol '%s' is not defined", g->name);
		else if (def && s->rb >= RB_EXT)
			error("cannot export '%s': it is an alias of an external symbol", g->name);
	}
}

static void write_object(FILE *f, const char *src)
{
	int i;
	long o;
	const char *base = strrchr(src, '/');
	fprintf(f, "ASM51-OBJ 1\n");
	if (!module_name[0]) {
		const char *dot;
		base = base ? base + 1 : src;
		dot = strrchr(base, '.');
		snprintf(module_name, sizeof module_name, "%.*s", dot ? (int)(dot - base) : (int)strlen(base), base);
	}
	fprintf(f, "MODULE ");
	put_name(f, module_name);
	fprintf(f, "\nUSING %X\n", using_mask);
	for (i = 0; i < nareas; i++) {
		Area *a = &areas[i];
		fprintf(f, "SEG %d ", i);
		put_name(f, a->name);
		fprintf(f, " %s %s %lX %s\n", spname[a->space], a->abs ? "ABS" : "REL", a->abs ? 0 : a->hi, alname[a->align]);
	}
	for (i = 0; i < nresv; i++)
		fprintf(f, "RES %d %lX %lX\n", resv[i].area, resv[i].lo, resv[i].n);
	for (i = 0; i < nareas; i++) {
		Area *a = &areas[i];
		if (!a->bused)
			continue;
		for (o = 0; o <= 0xFFFF;) {
			int n = 0, k;
			if (!a->bused[o]) {
				o++;
				continue;
			}
			while (n < 32 && o + n <= 0xFFFF && a->bused[o + n])
				n++;
			fprintf(f, "DATA %d %lX ", i, o);
			for (k = 0; k < n; k++)
				fprintf(f, "%02X", a->buf[o + k]);
			fputc('\n', f);
			o += n;
		}
	}
	for (i = 0; i < nglobs; i++) {
		Glob *g = &globs[i];
		Sym *s = find(symtab, g->name, case_fold());
		if (s && s->pass_def > 0) {
			if (!g->is_pub && !g->is_globl)
				continue;
			fprintf(f, "PUB ");
			put_name(f, g->name);
			fprintf(f, " %d %lX %s\n", s->rb ? s->rb - 1 : -1, s->val & 0xFFFF, kindname[s->kind]);
		} else if (g->is_ext || g->is_globl) {
			fprintf(f, "EXT %d ", i);
			put_name(f, g->name);
			fprintf(f, " %s\n", kindname[g->kind]);
		}
	}
	for (i = 0; i < nrelocs; i++) {
		Reloc *r = &relocs[i];
		fprintf(f, "REL %d %lX %s ", r->area, r->off, rname[r->type]);
		put_target(f, r->rb);
		fprintf(f, " %s%lX\n", r->addend < 0 ? "-" : "", r->addend < 0 ? -r->addend : r->addend);
	}
	fprintf(f, "END\n");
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

static int detect_dialect(const char *file)
{
	static const char *sd[] = { ".area", ".module", ".globl", ".org", ".db", ".dw", ".ds", ".byte", ".word",
	                            ".ascii", ".asciz", ".equ", ".include", ".if", ".blkb", NULL };
	char buf[MAXLINE];
	FILE *fp = fopen(file, "r");
	int r = D_ASM51, i;
	if (!fp)
		return D_ASM51;
	while (fgets(buf, sizeof buf, fp)) {
		char *p = buf, *c = strchr(buf, ';');
		if (c)
			*c = 0;
		p = (char *)skipws(p);
		if (strstr(p, "::")) {
			r = D_SDAS;
			break;
		}
		{
			char *colon = strchr(p, ':');
			if (colon && !strchr(p, '\'') && !strchr(p, '"'))
				p = (char *)skipws(colon + 1);
		}
		for (i = 0; sd[i]; i++) {
			size_t l = strlen(sd[i]);
			if (!strncasecmp_portable(p, sd[i], l) && !is_idc((unsigned char)p[l])) {
				r = D_SDAS;
				break;
			}
		}
		if (r == D_SDAS)
			break;
		if (*p == '$' || (is_id1((unsigned char)*p) && strncmp(p, ".", 1))) {
			char w[32];
			size_t k = 0;
			while (is_idc((unsigned char)p[k]) && k < sizeof w - 1)
				w[k] = p[k], k++;
			w[k] = 0;
			if (*p == '$' || ieq(w, "ORG") || ieq(w, "DB") || ieq(w, "END") || ieq(w, "CSEG"))
				break;
		}
	}
	fclose(fp);
	return r;
}

static void usage(FILE *f)
{
	fprintf(f,
	        "asm51 " ASM51_VERSION " - 8051 assembler (Intel ASM51/Keil A51 and sdas8051-style dialects)\n"
	        "usage: asm51 [options] source\n"
	        "  -c          make a relocatable object for ld51 (default output: source with .o51)\n"
	        "  -o FILE     Intel HEX output (default: source with .hex), or the object with -c\n"
	        "  -b FILE     also write a raw binary image\n"
	        "  -l FILE     write a listing\n"
	        "  -s FILE     write the symbol table\n"
	        "  -I DIR      add an include directory\n"
	        "  -D NAME[=V] predefine a symbol\n"
	        "  -x DIALECT  asm51 | sdas | auto (default: auto)\n"
	        "  -f BYTE     fill byte for gaps in the binary image (default 0xFF)\n"
	        "  -B ADDR     start address of the binary image (default 0)\n"
	        "  -n          do not write the HEX file\n"
	        "  -V          print the version\n");
}

int main(int argc, char **argv)
{
	const char *hexf = NULL, *binf = NULL, *lstf = NULL, *symf = NULL;
	long fill = 0xFF, binbase = 0;
	int nohex = 0, i, p;
	char *allocated_hex = NULL;
	for (i = 1; i < argc; i++) {
		const char *a = argv[i];
		const char *arg = NULL;
		if (a[0] != '-' || !a[1]) {
			if (main_file) {
				fprintf(stderr, "asm51: only one source file is supported\n");
				return 2;
			}
			main_file = a;
			continue;
		}
		if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
			usage(stdout);
			return 0;
		}
		if (!strcmp(a, "-V") || !strcmp(a, "--version")) {
			printf("asm51 %s\n", ASM51_VERSION);
			return 0;
		}
		if (!strcmp(a, "-n")) {
			nohex = 1;
			continue;
		}
		if (!strcmp(a, "-c")) {
			objmode = 1;
			continue;
		}
		if (strchr("oblsIDxfB", a[1]) && a[2] == 0) {
			if (i + 1 >= argc) {
				fprintf(stderr, "asm51: %s needs an argument\n", a);
				return 2;
			}
			arg = argv[++i];
		} else if (strchr("oblsIDxfB", a[1]))
			arg = a + 2;
		else {
			fprintf(stderr, "asm51: unknown option %s\n", a);
			usage(stderr);
			return 2;
		}
		switch (a[1]) {
		case 'o': hexf = arg; break;
		case 'b': binf = arg; break;
		case 'l': lstf = arg; break;
		case 's': symf = arg; break;
		case 'I':
			incdirs = realloc(incdirs, sizeof(char *) * (nincdirs + 1));
			incdirs[nincdirs++] = (char *)arg;
			break;
		case 'D':
			cmd_defs = realloc(cmd_defs, sizeof(char *) * (ncmd_defs + 1));
			cmd_defs[ncmd_defs++] = (char *)arg;
			break;
		case 'x':
			if (!strcmp(arg, "asm51")) dialect = D_ASM51;
			else if (!strcmp(arg, "sdas")) dialect = D_SDAS;
			else if (!strcmp(arg, "auto")) dialect = D_AUTO;
			else {
				fprintf(stderr, "asm51: unknown dialect %s\n", arg);
				return 2;
			}
			break;
		case 'f': fill = strtol(arg, NULL, 0) & 0xFF; break;
		case 'B': binbase = strtol(arg, NULL, 0); break;
		}
	}
	if (!main_file) {
		usage(stderr);
		return 2;
	}
	if (dialect == D_AUTO)
		dialect = detect_dialect(main_file);
	init_predef();

	for (p = 1; p <= 8; p++) {
		pass = p;
		run_pass();
		if (!objmode)
			layout_areas();
		if (!changed && p >= 2)
			break;
	}
	pass++;
	final_pass = 1;
	if (lstf) {
		lst = fopen(lstf, "w");
		if (!lst) {
			fprintf(stderr, "asm51: cannot write %s\n", lstf);
			return 1;
		}
		fprintf(lst, "asm51 %s listing of %s\n\n LOC  OBJ           LINE  SOURCE\n", ASM51_VERSION, main_file);
	}
	run_pass();
	if (objmode)
		check_globs();
	if (lst) {
		fprintf(lst, "\n");
		write_symbols(lst);
		fprintf(lst, "\n%d error(s), %d warning(s)\n", nerrors, nwarnings);
		fclose(lst);
	}
	if (nerrors) {
		fprintf(stderr, "asm51: %d error(s), %d warning(s); no output written\n", nerrors, nwarnings);
		return 1;
	}
	if (objmode) {
		FILE *f;
		if (binf) {
			fprintf(stderr, "asm51: -b needs an absolute image; link the object with ld51\n");
			return 2;
		}
		if (!hexf)
			hexf = allocated_hex = with_ext(main_file, ".o51");
		f = fopen(hexf, "w");
		if (!f) {
			fprintf(stderr, "asm51: cannot write %s\n", hexf);
			return 1;
		}
		write_object(f, main_file);
		fclose(f);
	} else if (!nohex) {
		FILE *f;
		if (!hexf)
			hexf = allocated_hex = with_ext(main_file, ".hex");
		f = fopen(hexf, "w");
		if (!f) {
			fprintf(stderr, "asm51: cannot write %s\n", hexf);
			return 1;
		}
		write_hex(f);
		fclose(f);
	}
	if (binf) {
		FILE *f = fopen(binf, "wb");
		long a;
		if (!f) {
			fprintf(stderr, "asm51: cannot write %s\n", binf);
			return 1;
		}
		for (a = binbase; a <= img_hi; a++)
			fputc(used[a] ? img[a] : (int)fill, f);
		fclose(f);
	}
	if (symf) {
		FILE *f = fopen(symf, "w");
		if (!f) {
			fprintf(stderr, "asm51: cannot write %s\n", symf);
			return 1;
		}
		write_symbols(f);
		fclose(f);
	}
	free(allocated_hex);
	(void)eval_defined;
	return 0;
}
