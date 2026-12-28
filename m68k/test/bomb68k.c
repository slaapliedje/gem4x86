/* BOMB68K.PRG: a 68k program that ends badly (tests/m68k.sh). Its menu's memory goes back before the menu does, as
 * AtariWorks's; then, with an hourglass for its pointer, it reads where nothing is. */
#include <gem.h>
#include <osbind.h>
#include <string.h>

static OBJECT menu[] = {
	{ -1, 1, 4, G_IBOX, 0, 0, { 0 }, 0, 0, 80, 25 },
	{ 4, 2, 2, G_BOX, 0, 0, { 0x1100 }, 0, 0, 80, 0x0201 },
	{ 1, 3, 3, G_IBOX, 0, 0, { 0 }, 2, 0, 6, 0x0301 },
	{ 2, -1, -1, G_TITLE, 0, 0, { 0 }, 0, 0, 6, 0x0301 },
	{ 0, 5, 5, G_IBOX, 0, 0, { 0 }, 0, 0x0301, 80, 19 },
	{ 4, 6, 6, G_BOX, 0, 0, { 0xFF1100 }, 2, 0, 20, 1 },
	{ 5, -1, -1, G_STRING, OF_LASTOB, 0, { 0 }, 0, 0, 20, 1 },
};

int main(void)
{
	OBJECT *t = (OBJECT *)Malloc(65536L);
	char *s = (char *)(t + 7);
	int i, h;

	appl_init();
	memcpy(t, menu, sizeof menu);
	strcpy(s, " Bomb");
	strcpy(s + 8, "  About...");
	t[3].ob_spec.free_string = s;
	t[6].ob_spec.free_string = s + 8;
	for (i = 0; i < 7; i++)
		rsrc_obfix(t, i);
	menu_bar(t, 1);
	evnt_timer(300);
	Mfree(t);
	evnt_timer(300);                        /* (the block goes for good with the next call) */
	(void)Malloc(-1L);
	menu_bar(t, 0);
	h = (int)Fcreate("BOMB68K.OUT", 0);
	Fwrite(h, 4L, "menu");
	Fclose(h);
	graf_mouse(BUSYBEE, 0);
	if (Fsfirst("BOMB68K.BEE", 0) == 0)
		return 0;                       /* and leaves it at that */
	i = *(volatile short *)0x70000000L;
	h = (int)Fcreate("NOT.OUT", 0);         /* not reached */
	return i + h;
}
