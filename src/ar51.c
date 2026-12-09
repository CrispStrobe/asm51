/*
 * ar51 - librarian for asm51 relocatable objects.
 *
 * A library is the line "!<ar51>" followed by members, each a line
 * "MEMBER <name> <size>" and then <size> bytes of the object, verbatim.
 * ld51 links only the members that define a symbol still undefined.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AR_MAGIC "!<ar51>\n"

typedef struct Member {
	char *name;
	char *data;
	size_t len;
} Member;

static Member *mem;
static int nmem;

static void die(const char *fmt, const char *a)
{
	fprintf(stderr, "ar51: ");
	fprintf(stderr, fmt, a);
	fputc('\n', stderr);
	exit(1);
}

static char *read_file(const char *file, size_t *len, int must)
{
	FILE *f = fopen(file, "rb");
	char *buf = NULL;
	size_t n = 0, cap = 0, r;
	if (!f) {
		if (must)
			die("cannot open %s", file);
		return NULL;
	}
	do {
		if (cap - n < 65536) {
			cap = cap ? cap * 2 : 131072;
			buf = realloc(buf, cap + 1);
			if (!buf)
				die("out of memory%s", "");
		}
		r = fread(buf + n, 1, cap - n, f);
		n += r;
	} while (r);
	fclose(f);
	buf[n] = 0;
	*len = n;
	return buf;
}

static const char *base_name(const char *p)
{
	const char *s = strrchr(p, '/'), *b = strrchr(p, '\\');
	if (b && (!s || b > s))
		s = b;
	return s ? s + 1 : p;
}

static void add_member(const char *name, char *data, size_t len)
{
	int i;
	for (i = 0; i < nmem; i++)
		if (!strcmp(mem[i].name, name)) {
			free(mem[i].data);
			mem[i].data = data;
			mem[i].len = len;
			return;
		}
	mem = realloc(mem, sizeof *mem * (size_t)(nmem + 1));
	if (!mem)
		die("out of memory%s", "");
	mem[nmem].name = malloc(strlen(name) + 1);
	if (!mem[nmem].name)
		die("out of memory%s", "");
	strcpy(mem[nmem].name, name);
	mem[nmem].data = data;
	mem[nmem].len = len;
	nmem++;
}

static void read_lib(const char *file, int must)
{
	size_t len, pos;
	char *buf = read_file(file, &len, must);
	if (!buf)
		return;
	if (len < strlen(AR_MAGIC) || memcmp(buf, AR_MAGIC, strlen(AR_MAGIC)))
		die("%s is not an ar51 library", file);
	pos = strlen(AR_MAGIC);
	while (pos < len) {
		char name[512], *d;
		long sz = 0;
		const char *nl = memchr(buf + pos, '\n', len - pos);
		if (!nl || sscanf(buf + pos, "MEMBER %511s %ld", name, &sz) != 2 || sz < 0 ||
		    (size_t)sz > len - (size_t)(nl + 1 - buf))
			die("%s: corrupt library", file);
		pos = (size_t)(nl + 1 - buf);
		d = malloc((size_t)sz + 1);
		if (!d)
			die("out of memory%s", "");
		memcpy(d, buf + pos, (size_t)sz);
		add_member(name, d, (size_t)sz);
		pos += (size_t)sz;
	}
	free(buf);
}

static void write_lib(const char *file)
{
	FILE *f = fopen(file, "wb");
	int i;
	if (!f)
		die("cannot write %s", file);
	fputs(AR_MAGIC, f);
	for (i = 0; i < nmem; i++) {
		fprintf(f, "MEMBER %s %lu\n", mem[i].name, (unsigned long)mem[i].len);
		fwrite(mem[i].data, 1, mem[i].len, f);
	}
	if (fclose(f))
		die("cannot write %s", file);
}

/* print the PUB lines of a member */
static void publics(const Member *m)
{
	const char *p = m->data, *end = m->data + m->len;
	while (p < end) {
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		size_t l = nl ? (size_t)(nl - p) : (size_t)(end - p);
		if (l > 4 && !memcmp(p, "PUB ", 4)) {
			const char *e = memchr(p + 4, ' ', l - 4);
			printf("\t%.*s\n", (int)((e ? e : p + l) - (p + 4)), p + 4);
		}
		p = nl ? nl + 1 : end;
	}
}

static void usage(FILE *f)
{
	fprintf(f, "ar51 - librarian for asm51 objects\n"
	           "usage: ar51 r LIB OBJ...   add or replace members (creates LIB)\n"
	           "       ar51 d LIB NAME...  delete members\n"
	           "       ar51 t LIB          list members (tv: with their public symbols)\n"
	           "       ar51 x LIB [NAME..] extract members into the current directory\n");
}

int main(int argc, char **argv)
{
	const char *op, *lib;
	int i, j;
	if (argc < 3) {
		usage(argc > 1 && !strcmp(argv[1], "-h") ? stdout : stderr);
		return argc > 1 && !strcmp(argv[1], "-h") ? 0 : 2;
	}
	op = argv[1];
	lib = argv[2];
	if (op[0] == '-')
		op++;
	if (op[0] == 'r') {
		read_lib(lib, 0);
		for (i = 3; i < argc; i++) {
			size_t len;
			char *d = read_file(argv[i], &len, 1);
			if (strncmp(d, "ASM51-OBJ ", 10))
				die("%s is not an asm51 object", argv[i]);
			add_member(base_name(argv[i]), d, len);
		}
		write_lib(lib);
	} else if (op[0] == 'd') {
		read_lib(lib, 1);
		for (i = 3; i < argc; i++) {
			for (j = 0; j < nmem && strcmp(mem[j].name, argv[i]); j++)
				;
			if (j == nmem)
				die("no member %s", argv[i]);
			free(mem[j].data);
			memmove(&mem[j], &mem[j + 1], sizeof *mem * (size_t)(nmem - j - 1));
			nmem--;
		}
		write_lib(lib);
	} else if (op[0] == 't') {
		read_lib(lib, 1);
		for (i = 0; i < nmem; i++) {
			printf("%s\n", mem[i].name);
			if (op[1] == 'v')
				publics(&mem[i]);
		}
	} else if (op[0] == 'x') {
		read_lib(lib, 1);
		for (i = 0; i < nmem; i++) {
			FILE *f;
			if (argc > 3) {
				for (j = 3; j < argc && strcmp(argv[j], mem[i].name); j++)
					;
				if (j == argc)
					continue;
			}
			if (strchr(mem[i].name, '/') || strchr(mem[i].name, '\\') || mem[i].name[0] == '.')
				die("refusing to extract member %s", mem[i].name);
			f = fopen(mem[i].name, "wb");
			if (!f)
				die("cannot write %s", mem[i].name);
			fwrite(mem[i].data, 1, mem[i].len, f);
			fclose(f);
		}
	} else {
		usage(stderr);
		return 2;
	}
	return 0;
}
