"""Turns harness.c's main into one that also goes to places, changes tracks, checks the picture and the subtitle against
the time, and can do all of that at random. Run once on the harness's source; it says if a piece isn't found."""
import sys

path = sys.argv[1]
source = open(path, encoding='utf-8').read()


def swap(old, new):
    global source
    if source.count(old) != 1:
        sys.exit('not found once: ' + old[:80])
    source = source.replace(old, new)


swap('''static int slot_luma[PLAYER_SLOTS_MAX];''', '''static int slot_luma[PLAYER_SLOTS_MAX];
// In a numbered video, the frame's number, written in 16 black or white squares along the top.
static int slot_number[PLAYER_SLOTS_MAX];''')

swap('''	slot_luma[slot] = (int)(sum / n);''', '''	slot_luma[slot] = (int)(sum / n);
	int number = 0;
	for (int bit = 0; bit < 16 && bit * 20 + 10 < f->width; bit++)
		number |= (f->data[0][10 * f->linesize[0] + bit * 20 + 10] > 128) << bit;
	slot_number[slot] = number;''')

swap('''	double pause_at = -1, pause_for = 0, close_at = -1, limit = 120, shows_after = 0;
	int slots = 12;''', '''	double pause_at = -1, pause_for = 0, close_at = -1, limit = 120, shows_after = 0;
	int slots = 12;
	// Things to do at times: go to a place, or change a track.
	struct {
		double at, to;
		char what;
		bool done;
	} todo[64];
	int todos = 0;
	bool numbered = false, check_subs = false;
	double chaos = 0;
	unsigned seed = 1;''')

swap('''		else if (!strcmp(argv[i], "--ahead"))
			shows_after = atof(argv[++i]);''', '''		else if (!strcmp(argv[i], "--ahead"))
			shows_after = atof(argv[++i]);
		else if (!strcmp(argv[i], "--seek") || !strcmp(argv[i], "--audio") || !strcmp(argv[i], "--sub")) {
			todo[todos].what = argv[i][3];
			todo[todos].at = atof(argv[++i]);
			todo[todos].to = atof(argv[++i]);
			todo[todos++].done = false;
		} else if (!strcmp(argv[i], "--numbered"))
			numbered = true;
		else if (!strcmp(argv[i], "--subs"))
			check_subs = true;
		else if (!strcmp(argv[i], "--chaos"))
			seed = (unsigned)atoi(argv[++i]), chaos = atof(argv[++i]);''')

swap('''	PlayerState state = PLAYER_OPENING;
	for (;;) {''', '''	PlayerState state = PLAYER_OPENING;
	// Since when it has been playing without anything done to it; pictures and subtitles are checked after a moment.
	double steady_since = -1, next_chaos = 0.5, chaos_over_at = -1, position_then = 0;
	int pictures_checked = 0, pictures_wrong = 0, subs_checked = 0, subs_wrong = 0, acts = 0;
	double worst_picture = 0;
	char sub_example[200] = "";
	// A place being gone to: what was asked, from where, and when.
	double asked = -1, asked_from = 0, asked_at = 0;
	srand(seed);
	for (;;) {''')

swap('''		const int slot = player_picture(p, shows_after);
		if (slot >= 0 && slot != current) {''', '''		// What's asked for, by the list or at random.
		PlayerState before = player_state(p);
		for (int i = 0; i < todos; i++)
			if (!todo[i].done && t >= todo[i].at && before != PLAYER_OPENING) {
				todo[i].done = true;
				if (todo[i].what == 's') {
					asked_from = player_position(p);
					player_seek(p, todo[i].to);
					asked = todo[i].to;
					asked_at = t;
				} else if (todo[i].what == 'a') {
					asked_from = asked = player_position(p);
					asked_at = t;
					player_set_audio(p, (int)todo[i].to);
				} else {
					player_set_subtitle(p, (int)todo[i].to);
				}
				furthest = 0;
				steady_since = -1;
				picture_at = -1;
			}
		if (chaos > 0 && t >= next_chaos && t < chaos) {
			PlayerInfo about;
			player_info(p, &about);
			PlayerTrack tracks[PLAYER_TRACKS_MAX];
			int now_track = 0;
			const int kind = rand() % 10;
			const double where = player_position(p);
			if (kind < 3)
				player_seek(p, where + (rand() % 2 ? 10 : -10));
			else if (kind == 3)
				player_seek(p, (double)(rand() % 1000) / 1000 * about.duration);
			else if (kind == 4)
				player_seek(p, rand() % 3 == 0 ? about.duration + 50 : rand() % 2 ? 0 : -20);
			else if (kind < 7) {
				player_pause(p, !paused);
				paused = !paused;
			} else if (kind == 7) {
				const int n = player_audio_tracks(p, tracks, &now_track);
				if (n)
					player_set_audio(p, rand() % n);
			} else if (kind == 8) {
				const int n = player_subtitle_tracks(p, tracks, &now_track);
				player_set_subtitle(p, n ? rand() % (n + 1) - 1 : -1);
			}
			acts++;
			// Often in quick succession.
			next_chaos = t + (rand() % 3 ? (double)(rand() % 120) / 1000 : (double)(rand() % 1500) / 1000);
			furthest = 0;
			steady_since = -1;
			picture_at = -1;
		}
		if (chaos > 0 && t >= chaos && chaos_over_at < 0) {
			player_pause(p, false);
			paused = false;
			player_seek(p, 5);
			chaos_over_at = t;
		}
		if (chaos_over_at >= 0 && position_then == 0 && t >= chaos_over_at + 1.5)
			position_then = player_position(p);
		if (chaos_over_at >= 0 && t >= chaos_over_at + 3.5) {
			const double moved = player_position(p) - position_then;
			printf("after %d random acts: went on %.2f s in 2 s%s\\n", acts, moved, moved > 1.7 && moved < 2.3 ? "" : "  STUCK");
			break;
		}

		const int slot = player_picture(p, shows_after);
		const PlayerState playing = player_state(p);
		if (playing != PLAYER_PLAYING)
			steady_since = -1;
		else if (steady_since < 0)
			steady_since = t;
		if (asked >= 0 && playing != PLAYER_SEEKING && playing != PLAYER_OPENING) {
			printf("asked %.2f from %.2f: at %.2f after %.0f ms\\n", asked, asked_from, player_position(p), (t - asked_at) * 1000);
			asked = -1;
		}
		if (check_subs && steady_since >= 0 && t - steady_since > 0.3) {
			PlayerTrack tracks[PLAYER_TRACKS_MAX];
			int which = -1;
			(void)player_subtitle_tracks(p, tracks, &which);
			const double at = player_position(p) + shows_after, part = at - floor(at);
			char text[200] = "";
			const bool there = player_subtitle(p, shows_after, text, sizeof text);
			if (which >= 0 && ((part > 0.04 && part < 0.46) || (part > 0.54 && part < 0.96))) {
				const bool due = part < 0.5;
				const char *const word = strstr(text, "cue ");
				const bool right = due ? there && word && atoi(word + 4) == (int)floor(at) : !there;
				subs_checked++;
				subs_wrong += !right;
				if (due && there && !sub_example[0])
					snprintf(sub_example, sizeof sub_example, "%s", text);
				if (!right && subs_wrong < 4)
					printf("subtitle at %.2f: '%s'\\n", at, text);
			}
		}
		if (slot >= 0 && slot != current) {''')

swap('''			last_luma = slot_luma[slot];''', '''			last_luma = slot_luma[slot];
			if (numbered && playing == PLAYER_PLAYING && steady_since >= 0 && t - steady_since > 0.2) {
				const double off = slot_number[slot] / 25.0 - (player_position(p) + shows_after);
				pictures_checked++;
				pictures_wrong += fabs(off) > 0.06;
				if (fabs(off) > fabs(worst_picture))
					worst_picture = off;
			}''')

swap('''		} else if (paused && t >= pause_at + pause_for) {''', '''		} else if (paused && !chaos && t >= pause_at + pause_for) {''')

swap('''	player_error(p, why, sizeof why);
	const double closing = now_s();''', '''	player_error(p, why, sizeof why);
	PlayerTrack tracks[PLAYER_TRACKS_MAX];
	int which = 0;
	int n = player_audio_tracks(p, tracks, &which);
	printf("sound tracks:");
	for (int i = 0; i < n; i++)
		printf(" %s[%s]", i == which ? "*" : "", tracks[i].name);
	n = player_subtitle_tracks(p, tracks, &which);
	printf("\\nsubtitle tracks:");
	for (int i = 0; i < n; i++)
		printf(" %s[%s]", i == which ? "*" : "", tracks[i].name);
	printf("\\nseeks %u, failed %u, last took %u ms\\n", stats.seeks, stats.seeks_failed, stats.seek_ms);
	if (pictures_checked)
		printf("pictures against the time: %d checked, %d off by over 60 ms, worst %.0f ms%s\\n", pictures_checked,
			pictures_wrong, worst_picture * 1000, pictures_wrong ? "  WRONG PICTURES" : "");
	if (subs_checked)
		printf("subtitles: %d looks, %d wrong, e.g. '%s'%s\\n", subs_checked, subs_wrong, sub_example,
			subs_wrong * 50 > subs_checked ? "  WRONG SUBTITLES" : "");
	const double closing = now_s();''')

swap('''(const char *[]){ "opening", "playing", "paused", "ended", "failed" }[state]''',
     '''(const char *[]){ "opening", "seeking", "playing", "paused", "ended", "failed" }[state]''')

open(path, 'w', encoding='utf-8', newline='\n').write(source)
print('harness updated')
