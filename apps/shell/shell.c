/* SHELL.PRG: a small command shell for gem4x86 (B2's "a command shell runs").
 *
 *   SHELL              interactive, reads lines with Cconrs
 *   SHELL file.bat     runs the file's lines, then exits with the last status
 *
 * Built-ins: dir cd type copy del ren mkdir rmdir echo mem ver cls help exit.
 * Anything else is a program: NAME, NAME.PRG, NAME.TTP, NAME.TOS, NAME.COM or NAME.EXE, run with
 * Pexec and the rest of the line as its command tail. "$?" in a line is the
 * last status. */
#include "tos.h"

#define FA_SUBDIR 0x10
#define EFILNF   -33

static LONG status;

static void perr(const char *what, LONG err)
{
	printf("%s: error %ld\n", what, err);
	status = err;
}

static void cwd(char *out)
{
	char path[128];
	LONG drv = Dgetdrv();
	path[0] = 0;
	Dgetpath(path, 0);
	snprintf(out, 140, "%c:%s", (char)('A' + drv), path[0] ? path : "\\");
}

static void cmd_dir(const char *spec)
{
	char pat[140];
	if (!*spec)
		spec = "*.*";
	strcpy(pat, spec);
	size_t n = strlen(pat);
	if (n && (pat[n - 1] == '\\' || pat[n - 1] == ':'))
		strcat(pat, "*.*");
	struct dta d;
	Fsetdta(&d);
	int files = 0;
	ULONG bytes = 0;
	for (LONG r = Fsfirst(pat, FA_SUBDIR); r == 0; r = Fsnext()) {
		unsigned y = 1980 + (d.d_date >> 9), mo = (d.d_date >> 5) & 15, da = d.d_date & 31;
		unsigned h = d.d_time >> 11, mi = (d.d_time >> 5) & 63;
		char when[20] = "";             /* ".." in a root's child has no date */
		if (d.d_date)
			snprintf(when, sizeof when, "%04u-%02u-%02u %02u:%02u", y, mo, da, h, mi);
		if (d.d_attrib & FA_SUBDIR)
			printf("%-13s <DIR>     %s\n", d.d_fname, when);
		else
			printf("%-13s %9lu %s\n", d.d_fname, d.d_length, when);
		files++;
		bytes += d.d_length;
	}
	printf("%d file(s), %lu bytes\n", files, bytes);
	status = 0;
}

static void cmd_cd(const char *p)
{
	char buf[140];
	if (!*p) {
		cwd(buf);
		printf("%s\n", buf);
		return;
	}
	if (p[1] == ':') {
		Dsetdrv(toupper((UBYTE)p[0]) - 'A');
		p += 2;
		if (!*p)
			return;
	}
	LONG r = Dsetpath(p);
	if (r)
		perr("cd", r);
	else
		status = 0;
}

static void cmd_type(const char *name)
{
	LONG h = Fopen(name, 0);
	if (h < 0) {
		perr(name, h);
		return;
	}
	char buf[257];
	LONG n;
	while ((n = Fread(h, 256, buf)) > 0) {
		buf[n] = 0;
		putstr(buf);
	}
	Fclose(h);
	status = 0;
}

static void cmd_copy(char *args)
{
	char *dst = strchr(args, ' ');
	if (!dst) {
		printf("usage: copy SRC DST\n");
		return;
	}
	*dst++ = 0;
	while (*dst == ' ')
		dst++;
	LONG in = Fopen(args, 0);
	if (in < 0) {
		perr(args, in);
		return;
	}
	LONG out = Fcreate(dst, 0);
	if (out < 0) {
		Fclose(in);
		perr(dst, out);
		return;
	}
	static char buf[8192];
	LONG n, total = 0;
	while ((n = Fread(in, sizeof buf, buf)) > 0) {
		if (Fwrite(out, n, buf) != n) {
			perr("write", -1);
			break;
		}
		total += n;
	}
	Fclose(in);
	Fclose(out);
	printf("%ld bytes copied\n", total);
	status = 0;
}

static void two_args(char *args, char **b)
{
	*b = strchr(args, ' ');
	if (*b) {
		*(*b)++ = 0;
		while (**b == ' ')
			(*b)++;
	}
}

/* Run a program: try the name, then with .PRG, .TTP, .TOS, .COM, .EXE. */
static void run(const char *name, const char *args)
{
	static const char *const ext[] = { "", ".PRG", ".TTP", ".TOS", ".COM", ".EXE" };
	char tail[128], path[140];
	size_t n = strlen(args);
	if (n > 125)
		n = 125;
	tail[0] = (char)n;
	memcpy(tail + 1, args, n);
	tail[n + 1] = 0;
	bool has_ext = strchr(name, '.') && strrchr(name, '.') > strrchr(name, '\\');
	for (int i = 0; i < 6; i++) {
		if (i && has_ext)
			break;
		snprintf(path, sizeof path, "%s%s", name, ext[i]);
		LONG r = Pexec(0, path, tail, NULL);
		if (r != EFILNF) {
			status = r;
			if (r < 0 && r >= -100)
				perr(path, r);
			return;
		}
	}
	printf("%s: not found\n", name);
	status = EFILNF;
}

static void expand(const char *in, char *out, size_t n)
{
	size_t k = 0;
	while (*in && k + 12 < n) {
		if (in[0] == '$' && in[1] == '?') {
			k += (size_t)snprintf(out + k, n - k, "%ld", status);
			in += 2;
		} else
			out[k++] = *in++;
	}
	out[k] = 0;
}

static bool execute(const char *raw)
{
	char line[256];
	expand(raw, line, sizeof line);
	char *cmd = line;
	while (*cmd == ' ' || *cmd == '\t')
		cmd++;
	size_t n = strlen(cmd);
	while (n && (cmd[n - 1] == ' ' || cmd[n - 1] == '\r' || cmd[n - 1] == '\n'))
		cmd[--n] = 0;
	if (!*cmd || *cmd == '#')
		return true;
	char *args = strchr(cmd, ' ');
	if (args) {
		*args++ = 0;
		while (*args == ' ')
			args++;
	} else
		args = cmd + n;

	char *b;
	if (!stricmp(cmd, "exit")) {
		if (*args)
			status = atol(args);
		return false;
	} else if (!stricmp(cmd, "dir") || !stricmp(cmd, "ls"))
		cmd_dir(args);
	else if (!stricmp(cmd, "cd"))
		cmd_cd(args);
	else if (!stricmp(cmd, "type") || !stricmp(cmd, "cat"))
		cmd_type(args);
	else if (!stricmp(cmd, "copy") || !stricmp(cmd, "cp"))
		cmd_copy(args);
	else if (!stricmp(cmd, "del") || !stricmp(cmd, "rm")) {
		LONG r = Fdelete(args);
		if (r) perr("del", r); else status = 0;
	} else if (!stricmp(cmd, "ren") || !stricmp(cmd, "mv")) {
		two_args(args, &b);
		LONG r = b ? Frename(args, b) : -1;
		if (r) perr("ren", r); else status = 0;
	} else if (!stricmp(cmd, "mkdir") || !stricmp(cmd, "md")) {
		LONG r = Dcreate(args);
		if (r) perr("mkdir", r); else status = 0;
	} else if (!stricmp(cmd, "rmdir") || !stricmp(cmd, "rd")) {
		LONG r = Ddelete(args);
		if (r) perr("rmdir", r); else status = 0;
	} else if (!stricmp(cmd, "echo")) {
		printf("%s\n", args);
		status = 0;
	} else if (!stricmp(cmd, "mem")) {
		printf("%ld bytes free\n", Malloc(-1));
		status = 0;
	} else if (!stricmp(cmd, "ver")) {
		LONG v = Sversion();
		printf("gem4x86 shell, GEMDOS %ld.%02lx\n", v & 0xff, (v >> 8) & 0xff);
		status = 0;
	} else if (!stricmp(cmd, "cls"))
		putstr("\033E");
	else if (!stricmp(cmd, "help"))
		putstr("dir cd type copy del ren mkdir rmdir echo mem ver cls exit,\n"
		       "or the name of a program (.PRG .TTP .TOS .COM .EXE) and its arguments.\n");
	else
		run(cmd, args);
	return true;
}

static int run_script(const char *name)
{
	LONG h = Fopen(name, 0);
	if (h < 0) {
		perr(name, h);
		return (int)h;
	}
	static char text[8192];
	LONG n = Fread(h, sizeof text - 1, text);
	Fclose(h);
	text[n > 0 ? n : 0] = 0;
	char prompt[140];
	for (char *line = text; *line;) {
		char *nl = strchr(line, '\n');
		if (nl)
			*nl = 0;
		cwd(prompt);
		printf("%s> %s\n", prompt, line);
		if (!execute(line))
			break;
		if (!nl)
			break;
		line = nl + 1;
	}
	return (int)status;
}

int main(int argc, char **argv)
{
	if (argc > 1) {
		return run_script(argv[1]);
	}
	putstr("\033e");                    /* cursor on */
	execute("ver");
	putstr("Type help for the commands.\n");
	for (;;) {
		char prompt[140], buf[2 + 200];
		cwd(prompt);
		printf("%s> ", prompt);
		buf[0] = (char)200;
		buf[1] = 0;
		Cconrs(buf);
		putstr("\n");
		buf[2 + (UBYTE)buf[1]] = 0;
		if (!execute(buf + 2))
			break;
	}
	return (int)status;
}
