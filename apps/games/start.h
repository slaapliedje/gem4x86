/* How a game is started: GOG's own words for that are the settings of the DOSBox it comes with. */
#ifndef START_H
#define START_H
struct start {
	char conf[300];                 /* the settings with the commands: TOS runs them itself (dos/shell.c) */
	char work[300];                 /* the folder paths in them start from, "": the game's, or one in it */
	char prog[300];                 /* the program in them that comes first, with its folder; "": not found */
	char args[128];
	char speed[40];                 /* cycles= of the settings, "" if none say anything */
	char disc[300];                 /* the image of a CD it wants in the drive, or "" */
};
int start_net(struct start *s, int host);                /* the settings for playing over the network instead: 1, or 0: there are none */
int start_find(const char *dir, struct start *s);       /* the game in this folder (with a \ at its end): 1, or 0 */
int start_windows(const char *dir, struct start *s);    /* the Windows program that GOG starts first, for games that have one: 1, or 0 */
int start_suit(const char *dir, int slow);         /* settings GOG made for the PCs of today, for one with a 3dfx card: 1, if there were any to change */
int start_keys(const char *dir, const struct start *s);  /* the joystick's keys for this game, if we know them and it has none yet */
#endif
