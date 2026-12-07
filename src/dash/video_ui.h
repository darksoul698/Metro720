// The video screen: a file played over the dashboard, with its bar, subtitles and options. Part of main.c, which includes it once
// after the explorer's screens: it draws with main.c's own calls, and the explorer's list gives it the files before and after.
//
// B stops, A pauses and plays, the D-pad's left and right skip (held, faster), LB and RB go to the file before and after, X turns the
// subtitles on and off, and Y opens the options.

enum {
	VID_BAR_MS = 4000,
	VID_MESSAGE_MS = 2500,
	// Skipping: a tap's step in seconds; held, after this long it repeats this often with longer steps; it goes there this long
	// after the last press. Presses the same way this close together add up on the number shown.
	VID_SKIP_S = 5,
	VID_PILE_MS = 1000,
	VID_HOLD_MS = 500,
	VID_REPEAT_MS = 200,
	VID_SETTLE_MS = 300,
	VID_LIST_MAX = 400,
	VID_SUB_LINES = 6,
};

enum { VID_MENU_NONE, VID_MENU_OPTIONS, VID_MENU_PICK, VID_MENU_DETAILS };
// The options, in order; the first four open a list of choices.
enum { VID_ROW_SUBTITLES, VID_ROW_SOUND, VID_ROW_PICTURE, VID_ROW_SUBSIZE, VID_ROW_SUBDELAY, VID_ROW_AGAIN, VID_ROW_DETAILS, VID_ROWS };
// How late the subtitles are shown, in quarters of a second (less than 0 for early), kept for the file being played.
static int vid_sub_delay_q;

static const char *const vid_picture_names[VIDEO_SIZES] = { "Fit", "Fill", "Stretch", "Original" };
static const char *const vid_sub_size_names[3] = { "Small", "Medium", "Large" };
static const float vid_sub_scale[3] = { 0.82f, 1.0f, 1.3f };

// The screen is up, from the moment a file is chosen to the moment the explorer is back; leaving is set once it is on its way out.
static bool vid_on, vid_leaving;
static bool vid_is_on(void) { return vid_on; }
static Slide vid_slide = { 0.0f, 0.0f, 0.0f, 1.0f };
// How far the screen is in, 0 to 1: the dashboard fades to black over the first half and the picture comes out of black over the rest.
static float vid_e, vid_osd_e, vid_menu_e;
// The player's other animations, each from 0 to 1: the pause mark coming in, the flash when it goes on, the line thickening and the
// skip's number, and the message sliding in. Where a skip began, the seconds its presses add up to, and which way.
static float vid_pause_e, vid_flash, vid_grow_e, vid_skip_e, vid_msg_e;
static double vid_skip_from, vid_skip_sum;
static int vid_skip_way;
static int vid_prev_state = -1;
static Player *vid_player;
static PlayerState vid_state = PLAYER_OPENING;
static char vid_folder[FSX_PATH], vid_name[FSX_NAME];
static char (*vid_list)[FSX_NAME];
static int vid_list_count, vid_list_at, vid_next_at = -1;
static int vid_picture_size = VIDEO_FIT, vid_sub_size = 1;
static char vid_language[8] = "eng";
// The Videos screen's settings, kept with the others: going back to where a video was stopped, and going on to the next file.
static bool vid_resume_on = true, vid_auto_next = true;
// Whether short messages show on the screen (the subtitles changed, and so on), and whether the bar is kept on the screen (down shows it,
// up hides it).
static bool vid_notes_on = true, vid_bar_pinned;
// Where the file being opened starts, in seconds, and whether the files before and after it are the media screen's library's.
static double vid_pending_start;
static bool vid_from_library;
// The media screen's (media_ui.h): a place to start again from is kept, and the videos of a folder are listed for the playlist.
static void media_resume_note(const char *folder, const char *name, double position, double duration);
static int media_folder_videos(const char *folder, char (*out)[FSX_NAME], int max);
static uint32_t vid_before, vid_frames;
static int32_t vid_priority = -1;
static uint64_t vid_frame_began_us, vid_opened_ms, vid_bar_until, vid_message_until, vid_seeking_since, vid_over_since;
static char vid_message[96];
static bool vid_told_info;
static int vid_menu, vid_menu_sel, vid_pick_row, vid_pick_sel, vid_way_before;
static int vid_last_subtitles;
static PlayerState vid_last_state = PLAYER_OPENING;
static uint64_t vid_file_size;
// Where a frame's time goes: the work before asking for the screen, the wait for it, and the drawing after.
static uint64_t vid_end_us, vid_asked_us;
static uint32_t vid_pre_most_us, vid_pre_slow, vid_wait_most_us, vid_frames_counted;
static uint64_t vid_us(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000;
}

// A skip being chosen: where to, and when its button went down, last stepped and last was held.
static struct {
	bool on;
	double to;
	uint64_t down, stepped, held;
} vid_skip;

static uint64_t vid_now_ms(void)
{
	return (uint64_t)apps_now_ms();
}

static bool vid_is_video(const char *name)
{
	static const char *const endings[] = { ".mkv", ".mp4", ".m4v", ".avi", ".mov", ".wmv", ".ts", ".m2ts", ".mts", ".webm", ".flv",
		".mpg", ".mpeg", ".divx", ".ogv", ".3gp", ".vob" };
	for (size_t i = 0; i < sizeof endings / sizeof endings[0]; i++)
		if (apps_ends(name, endings[i]))
			return true;
	return false;
}

// ---- what is kept between videos: the picture size, the subtitles' size and the language to look for

static void vid_settings_load(void)
{
	FILE *const f = fopen("game:/video.ini", "r");
	if (!f)
		return;
	char line[80];
	while (fgets(line, sizeof line, f)) {
		int value;
		if (sscanf(line, "picture=%d", &value) == 1 && value >= 0 && value < VIDEO_SIZES)
			vid_picture_size = value;
		else if (sscanf(line, "subtitle_size=%d", &value) == 1 && value >= 0 && value < 3)
			vid_sub_size = value;
		else if (sscanf(line, "resume=%d", &value) == 1)
			vid_resume_on = value != 0;
		else if (sscanf(line, "next=%d", &value) == 1)
			vid_auto_next = value != 0;
		else if (sscanf(line, "notes=%d", &value) == 1)
			vid_notes_on = value != 0;
		else if (!strncmp(line, "language=", 9)) {
			line[strcspn(line, "\r\n")] = 0;
			snprintf(vid_language, sizeof vid_language, "%.7s", line + 9);
		}
	}
	fclose(f);
}

static void vid_settings_save(void)
{
	FILE *const f = fopen("game:/video.ini", "w");
	if (!f)
		return;
	fprintf(f, "picture=%d\nsubtitle_size=%d\nlanguage=%s\nresume=%d\nnext=%d\nnotes=%d\n", vid_picture_size, vid_sub_size,
		vid_language, vid_resume_on, vid_auto_next, vid_notes_on);
	fclose(f);
}

static void vid_say(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void vid_say(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	vsnprintf(vid_message, sizeof vid_message, format, args);
	va_end(args);
	vid_message_until = vid_notes_on ? vid_now_ms() + VID_MESSAGE_MS : 0;
}

static void vid_report(const char *what)
{
	if (!vid_player)
		return;
	PlayerStats s;
	player_stats(vid_player, &s);
	VideoPacing p;
	video_pacing(&p);
	XsdkPresentStats present;
	xsdk_present_stats(&present);
	video_log("%s at %.1f s: decoded %u, shown %u, late %u, passed %u, errors %u, sound ran out %u times; skips %u, failed %u", what,
		player_position(vid_player), (unsigned)s.decoded, (unsigned)s.shown, (unsigned)s.late, (unsigned)s.passed,
		(unsigned)s.errors, (unsigned)s.starved, (unsigned)s.seeks, (unsigned)s.seeks_failed);
	video_log("  ready %u pictures, %u ms of sound, %u KB read ahead, %llu bytes read; picture behind %d ms, at most %d",
		(unsigned)s.ready, (unsigned)s.audio_buffered_ms, (unsigned)s.read_buffered_kb, (unsigned long long)s.bytes_read,
		(int)s.last_behind_ms, (int)s.most_behind_ms);
	video_log("  keeping a picture %u us, at most %u; screen missed %u of %u refreshes",
		(unsigned)(p.kept ? p.keep_total_us / p.kept : 0), (unsigned)p.keep_most_us, (unsigned)present.missed,
		(unsigned)present.vblanks);
	video_log("  pictures on screen for 1/2/3/4/5+ refreshes: %u/%u/%u/%u/%u; drawing at most %u us, over 12000 us %u times",
		(unsigned)p.held[0], (unsigned)p.held[1], (unsigned)p.held[2], (unsigned)p.held[3], (unsigned)p.held[4],
		(unsigned)p.draw_most_us, (unsigned)p.draw_slow);
	video_log("  work before the screen is asked for: at most %u us, over 8000 us %u times of %u frames; longest wait for the screen %u us; "
		"downloads %s", (unsigned)vid_pre_most_us, (unsigned)vid_pre_slow, (unsigned)vid_frames_counted, (unsigned)vid_wait_most_us,
		tr_busy() ? "going" : "not going");
}

// ---- opening and leaving

static void vid_list_free(void)
{
	free(vid_list);
	vid_list = NULL;
	vid_list_count = vid_list_at = 0;
}

// The videos in the explorer's folder, in its order, and where the chosen one is among them.
static void vid_list_make(const char *name)
{
	vid_list_free();
	vid_list = calloc(VID_LIST_MAX, sizeof *vid_list);
	if (!vid_list)
		return;
	// From the media screen: the library's videos in the file's folder.
	if (vid_from_library) {
		vid_list_count = media_folder_videos(vid_folder, vid_list, VID_LIST_MAX);
		for (int i = 0; i < vid_list_count; i++)
			if (!strcmp(vid_list[i], name))
				vid_list_at = i;
		if (vid_list_count)
			return;
	}
	bool found = false;
	for (int i = 0; i < fm_count; i++) {
		if (fm_list[i].folder || !vid_is_video(fm_list[i].name))
			continue;
		const bool chosen = !strcmp(fm_list[i].name, name);
		if (vid_list_count >= VID_LIST_MAX) {
			// The one chosen has to be in the list even from far down a big folder.
			if (!chosen || found)
				continue;
			vid_list_count--;
		}
		if (chosen) {
			vid_list_at = vid_list_count;
			found = true;
		}
		snprintf(vid_list[vid_list_count++], sizeof vid_list[0], "%s", fm_list[i].name);
	}
}

// Starts the file at index i of the list: the player is opened, and what was said of the one before is forgotten.
static bool vid_start_file(int i)
{
	char path[FSX_PATH];
	if (i < 0 || i >= vid_list_count || !fsx_join(path, sizeof path, vid_folder, vid_list[i]))
		return false;
	vid_list_at = i;
	vid_sub_delay_q = 0;
	// The track last shown was the file before's.
	vid_last_subtitles = 0;
	snprintf(vid_name, sizeof vid_name, "%s", vid_list[i]);
	FsxInfo info;
	vid_file_size = fsx_stat(path, &info) ? info.size : 0;
	video_forget_picture();
	video_pacing_reset();
	vid_pre_most_us = vid_pre_slow = vid_wait_most_us = vid_frames_counted = 0;
	vid_skip.on = false;
	vid_menu = VID_MENU_NONE;
	vid_told_info = false;
	vid_frames = 0;
	vid_message[0] = 0;
	vid_state = vid_last_state = PLAYER_OPENING;
	vid_over_since = 0;
	vid_opened_ms = vid_now_ms();
	vid_player = video_start(path, vid_language);
	video_log("playing %s", path);
	vid_bar_until = vid_now_ms() + VID_BAR_MS;
	vid_bar_pinned = false;
	return vid_player != NULL;
}

// A video chosen: the screen comes up over what was there, with the files beside it in the list. It starts start seconds in.
static void vid_open_at(const char *folder, const char *name, double start, bool from_library)
{
	if (vid_on)
		return;
	vid_settings_load();
	vid_from_library = from_library;
	vid_pending_start = start;
	char why[120] = "";
	// The sound effects hand the sound output over: the player opens it for itself.
	sfx_close();
	if (!video_prepare(BUFFERS, screen_w, screen_h, why, sizeof why)) {
		if (sound_on)
			(void)sfx_init();
		pop_info("This video can't be played", why);
		return;
	}
	snprintf(vid_folder, sizeof vid_folder, "%s", folder);
	vid_list_make(name);
	if (!vid_list_count) {
		video_unprepare();
		if (sound_on)
			(void)sfx_init();
		pop_info("This video can't be played", "Out of memory.");
		return;
	}
	// The drawing goes ahead of the decoding on its hardware thread.
	(void)xsdk_thread_set_priority(XSDK_CURRENT_THREAD, 1, &vid_priority);
	vid_before = 0xFFFFFFFF;
	vid_e = vid_osd_e = vid_menu_e = 0.0f;
	vid_skip_way = 0;
	vid_skip_e = 0.0f;
	vid_slide = (Slide){ 0.0f, 0.0f, 0.0f, 1.0f };
	vid_leaving = false;
	vid_next_at = -1;
	vid_last_subtitles = 0;
	vid_on = true;
	if (!vid_start_file(vid_list_at)) {
		vid_leaving = true;
		pop_info("This video can't be played", "The player didn't start.");
	}
}

// A on a video in the explorer.
static void vid_open(const char *folder, const char *name)
{
	vid_open_at(folder, name, 0.0, false);
}

// Keeps where the file is, to start again from.
static void vid_note_position(void)
{
	if (!vid_player || vid_state == PLAYER_OPENING || vid_state == PLAYER_FAILED || vid_pending_start > 0)
		return;
	PlayerInfo info;
	player_info(vid_player, &info);
	media_resume_note(vid_folder, vid_name, vid_state == PLAYER_ENDED ? info.duration : player_position(vid_player), info.duration);
}

// Back to the explorer: the picture fades, and the player closes while it does.
static void vid_leave(void)
{
	if (!vid_on || vid_leaving)
		return;
	vid_note_position();
	vid_report("left");
	vid_leaving = true;
	vid_menu = VID_MENU_NONE;
	vid_skip.on = false;
	vid_next_at = -1;
	if (vid_player) {
		video_stop(vid_player);
		vid_player = NULL;
	}
}

// Goes to another file in the list; the player closes first, and the next opens when it is done.
static void vid_go(int i)
{
	if (!vid_on || vid_leaving || i < 0 || i >= vid_list_count || video_closing())
		return;
	vid_note_position();
	vid_report("went on");
	vid_pending_start = 0;
	vid_next_at = i;
	vid_menu = VID_MENU_NONE;
	vid_skip.on = false;
	video_forget_picture();
	if (vid_player) {
		video_stop(vid_player);
		vid_player = NULL;
	}
	vid_state = PLAYER_OPENING;
	snprintf(vid_name, sizeof vid_name, "%s", vid_list[i]);
}

// What is done with the screen once it is out: everything is put back as it was.
static void vid_cleanup(void)
{
	video_forget_picture();
	video_unprepare();
	if (vid_priority >= 0)
		(void)xsdk_thread_set_priority(XSDK_CURRENT_THREAD, vid_priority, NULL);
	vid_priority = -1;
	vid_list_free();
	vid_on = vid_leaving = false;
	vid_e = vid_osd_e = vid_menu_e = 0.0f;
	vid_skip_way = 0;
	vid_skip_e = 0.0f;
	if (sound_on)
		(void)sfx_init();
	// The B that left is still down: the explorer isn't to take it.
	apps_buttons_before = 0xFFFFFFFF;
}

// Once a frame, before the pad is read.
static void vid_tick(void)
{
	// The Guide and system dialogs: the video stops under them and stays paused, which also leaves them the processor.
	static bool system_ui;
	const bool system_ui_before = system_ui;
	system_ui = vid_on && XamIsUIActive();
	if (!vid_on)
		return;
	if (system_ui != system_ui_before) {
		video_log("system screen %s, state %d, at %.1f s", system_ui ? "opened" : "closed", (int)vid_state,
			vid_player ? player_position(vid_player) : 0.0);
		// The B or A that closed it may still be down: it isn't to leave the video or start it again.
		if (!system_ui)
			vid_before = 0xFFFFFFFF;
	}
	// Asked whenever it plays, so one that was still opening or skipping is caught as it starts.
	if (system_ui && vid_player && !vid_leaving && vid_state == PLAYER_PLAYING)
		player_pause(vid_player, true);
	slide_step(&vid_slide, vid_leaving ? 0.0f : 1.0f);
	vid_e = vid_slide.value;
	if (video_finished()) {
		video_log("closed");
		if (vid_next_at >= 0 && !vid_leaving) {
			const int next = vid_next_at;
			vid_next_at = -1;
			if (!vid_start_file(next))
				vid_leave();
		}
	}
	if (vid_leaving && !vid_player && !video_closing() && vid_e <= 0.001f) {
		vid_cleanup();
		return;
	}
	if (!vid_player || vid_leaving)
		return;
	const uint64_t now = vid_now_ms();
	// A line a minute: if the player is ever left unable to be closed, the log shows how far it and the frame loop got.
	static uint64_t beat;
	if (now - beat >= 60000) {
		beat = now;
		video_log("still running, at %.0f s, state %d, menu %d", player_position(vid_player), (int)vid_state, (int)vid_menu);
	}
	if (vid_state != vid_last_state) {
		static const char *const states[] = { "opening", "skipping", "playing", "paused", "ended", "failed" };
		video_log("%s after %.2f s, at %.2f s of the video", states[vid_state], (double)(now - vid_opened_ms) / 1000.0,
			player_position(vid_player));
		if (vid_last_state == PLAYER_SEEKING) {
			PlayerStats s;
			player_stats(vid_player, &s);
			video_log("  got there in %u ms", (unsigned)s.seek_ms);
		}
		if (vid_state == PLAYER_PLAYING && vid_last_state == PLAYER_OPENING)
			vid_bar_until = now + VID_BAR_MS;
		if (vid_state == PLAYER_SEEKING)
			vid_seeking_since = now;
		vid_over_since = vid_state == PLAYER_ENDED || vid_state == PLAYER_FAILED ? now : 0;
		if (vid_state == PLAYER_FAILED) {
			char why[200];
			player_error(vid_player, why, sizeof why);
			video_log("  %s", why);
		}
		vid_last_state = vid_state;
	}
	if (vid_pending_start > 0 && vid_state == PLAYER_PLAYING) {
		video_log("starting at %.1f s", vid_pending_start);
		player_seek(vid_player, vid_pending_start);
		vid_pending_start = 0;
	}
	if (!vid_told_info) {
		PlayerInfo info;
		player_info(vid_player, &info);
		if (info.width) {
			vid_told_info = true;
			video_log("%s %dx%d, %.3f pictures a second, %.0f s; sound %s, sent as %d channels", info.video, info.width, info.height,
				info.frames_a_second, info.duration, info.audio[0] ? info.audio : "none", info.audio_channels);
			PlayerTrack tracks[PLAYER_TRACKS_MAX];
			int now_track = -1;
			int count = player_audio_tracks(vid_player, tracks, &now_track);
			for (int i = 0; i < count; i++)
				video_log("  sound track %d%s: %s", i + 1, i == now_track ? " (playing)" : "", tracks[i].name);
			count = player_subtitle_tracks(vid_player, tracks, &now_track);
			for (int i = 0; i < count; i++)
				video_log("  subtitles %d%s: %s", i + 1, i == now_track ? " (showing)" : "", tracks[i].name);
			if (!count)
				video_log("  no text subtitles");
		}
	}
	// A file that has ended goes on to the next, if there is one.
	if (vid_auto_next && !system_ui && vid_state == PLAYER_ENDED &&vid_list_count > 1 && vid_list_at + 1 < vid_list_count && now - vid_over_since > 1500) {
		video_log("ended; on to the next file");
		vid_go(vid_list_at + 1);
	}
}

// ---- the pad

static void vid_cycle(int row, int step)
{
	if (row == VID_ROW_SUBTITLES) {
		PlayerTrack tracks[PLAYER_TRACKS_MAX];
		int now = -1;
		const int count = player_subtitle_tracks(vid_player, tracks, &now);
		if (count) {
			const int next = (now + 1 + step + count + 1) % (count + 1) - 1;
			player_set_subtitle(vid_player, next);
			if (next >= 0)
				vid_last_subtitles = next;
			video_log("subtitles: %s", next < 0 ? "off" : tracks[next].name);
		}
	} else if (row == VID_ROW_SOUND) {
		PlayerTrack tracks[PLAYER_TRACKS_MAX];
		int now = -1;
		const int count = player_audio_tracks(vid_player, tracks, &now);
		if (count > 1) {
			const int next = (now + step + count) % count;
			video_log("sound track: %s, at %.1f s", tracks[next].name, player_position(vid_player));
			player_set_audio(vid_player, next);
		}
	} else if (row == VID_ROW_PICTURE) {
		vid_picture_size = (vid_picture_size + step + VIDEO_SIZES) % VIDEO_SIZES;
		vid_settings_save();
	} else if (row == VID_ROW_SUBSIZE) {
		vid_sub_size = (vid_sub_size + step + 3) % 3;
		vid_settings_save();
	} else if (row == VID_ROW_SUBDELAY) {
		vid_sub_delay_q += step;
		vid_sub_delay_q = vid_sub_delay_q < -40 ? -40 : vid_sub_delay_q > 40 ? 40 : vid_sub_delay_q;
	}
}

// The choices of an option for its list: how many, and which one is the present.
static int vid_choices(int row, PlayerTrack tracks[PLAYER_TRACKS_MAX], int *current)
{
	if (row == VID_ROW_SUBTITLES) {
		int now = -1;
		const int count = player_subtitle_tracks(vid_player, tracks, &now);
		*current = now + 1;
		return count + 1;
	}
	if (row == VID_ROW_SOUND)
		return player_audio_tracks(vid_player, tracks, current);
	*current = row == VID_ROW_PICTURE ? vid_picture_size : vid_sub_size;
	return row == VID_ROW_PICTURE ? VIDEO_SIZES : 3;
}

static void vid_choose(int row, int index)
{
	if (row == VID_ROW_SUBTITLES) {
		player_set_subtitle(vid_player, index - 1);
		if (index > 0)
			vid_last_subtitles = index - 1;
	} else if (row == VID_ROW_SOUND) {
		PlayerTrack tracks[PLAYER_TRACKS_MAX];
		int now = -1;
		const int count = player_audio_tracks(vid_player, tracks, &now);
		if (index != now && index < count) {
			video_log("sound track: %s, at %.1f s", tracks[index].name, player_position(vid_player));
			player_set_audio(vid_player, index);
		}
	} else if (row == VID_ROW_PICTURE) {
		vid_picture_size = index;
		vid_settings_save();
	} else {
		vid_sub_size = index;
		vid_settings_save();
	}
}

static void vid_input(const INPUT_GAMEPAD *pad, bool up, bool down)
{
	const uint32_t held = pad->buttons;
	const uint32_t pressed = vid_before == 0xFFFFFFFF ? 0 : held & ~vid_before;
	vid_before = held;
	if (pressed & INPUT_GAMEPAD_B)
		video_log("B pressed (menu %d, leaving %d, state %d)", (int)vid_menu, (int)vid_leaving, (int)vid_state);
	if (vid_leaving)
		return;
	const uint64_t now = vid_now_ms();
	if (pressed && vid_over_since)
		vid_over_since = now;
	const bool failed = vid_state == PLAYER_FAILED || !vid_player;
	if (vid_menu != VID_MENU_NONE) {
		if (!vid_player) {
			vid_menu = VID_MENU_NONE;
			return;
		}
		if (vid_menu == VID_MENU_OPTIONS) {
			if (pressed & (INPUT_GAMEPAD_B | INPUT_GAMEPAD_Y)) {
				vid_menu = VID_MENU_NONE;
				sfx_play(SFX_BACK);
			} else if (up) {
				vid_menu_sel = (vid_menu_sel + VID_ROWS - 1) % VID_ROWS;
			} else if (down) {
				vid_menu_sel = (vid_menu_sel + 1) % VID_ROWS;
			} else if (pressed & INPUT_GAMEPAD_DPAD_LEFT) {
				vid_cycle(vid_menu_sel, -1);
			} else if (pressed & INPUT_GAMEPAD_DPAD_RIGHT) {
				vid_cycle(vid_menu_sel, 1);
			} else if (pressed & INPUT_GAMEPAD_A) {
				if (vid_menu_sel == VID_ROW_AGAIN) {
					video_log("start from the beginning");
					player_seek(vid_player, 0);
					vid_menu = VID_MENU_NONE;
				} else if (vid_menu_sel == VID_ROW_SUBDELAY) {
					vid_sub_delay_q = 0;
				} else if (vid_menu_sel == VID_ROW_DETAILS) {
					vid_menu = VID_MENU_DETAILS;
				} else {
					PlayerTrack tracks[PLAYER_TRACKS_MAX];
					int current = 0;
					const int count = vid_choices(vid_menu_sel, tracks, &current);
					if (count > 1 || vid_menu_sel == VID_ROW_SUBTITLES) {
						vid_menu = VID_MENU_PICK;
						vid_pick_row = vid_menu_sel;
						vid_pick_sel = current;
					}
				}
			}
		} else if (vid_menu == VID_MENU_PICK) {
			PlayerTrack tracks[PLAYER_TRACKS_MAX];
			int current = 0;
			const int count = vid_choices(vid_pick_row, tracks, &current);
			if (pressed & INPUT_GAMEPAD_B) {
				vid_menu = VID_MENU_OPTIONS;
			} else if (up && vid_pick_sel > 0) {
				vid_pick_sel--;
			} else if (down && vid_pick_sel + 1 < count) {
				vid_pick_sel++;
			} else if (pressed & INPUT_GAMEPAD_A) {
				vid_choose(vid_pick_row, vid_pick_sel);
				vid_menu = VID_MENU_OPTIONS;
			}
		} else if (pressed & (INPUT_GAMEPAD_A | INPUT_GAMEPAD_B | INPUT_GAMEPAD_Y)) {
			vid_menu = VID_MENU_OPTIONS;
		}
		return;
	}
	if (pressed & INPUT_GAMEPAD_B) {
		vid_leave();
		sfx_play(SFX_BACK);
		return;
	}
	if (failed)
		return;
	if (vid_state == PLAYER_OPENING)
		return;
	// Down brings the bar up and keeps it; up takes it away.
	if (down)
		vid_bar_pinned = true;
	if (up) {
		vid_bar_pinned = false;
		vid_bar_until = 0;
	}
	if (pressed & INPUT_GAMEPAD_A) {
		if (vid_state == PLAYER_ENDED) {
			video_log("again from the beginning");
			player_seek(vid_player, 0);
		} else {
			player_pause(vid_player, vid_state != PLAYER_PAUSED);
		}
	}
	if (pressed & INPUT_GAMEPAD_Y) {
		vid_menu = VID_MENU_OPTIONS;
		vid_menu_sel = 0;
	}
	if (pressed & INPUT_GAMEPAD_X) {
		PlayerTrack tracks[PLAYER_TRACKS_MAX];
		int showing = -1;
		const int count = player_subtitle_tracks(vid_player, tracks, &showing);
		if (showing >= 0)
			vid_last_subtitles = showing;
		const int next = !count || showing >= 0 ? -1 : vid_last_subtitles < count ? vid_last_subtitles : 0;
		player_set_subtitle(vid_player, next);
		if (!count)
			vid_say("This video has no text subtitles");
		else if (next < 0)
			vid_say("Subtitles off");
		else
			vid_say("Subtitles: %.60s", tracks[next].name);
		video_log("%s", vid_message);
	}
	if ((pressed & INPUT_GAMEPAD_LEFT_SHOULDER) || (pressed & INPUT_GAMEPAD_RIGHT_SHOULDER)) {
		const int step = pressed & INPUT_GAMEPAD_LEFT_SHOULDER ? -1 : 1;
		if (vid_list_count > 1) {
			vid_go((vid_list_at + step + vid_list_count) % vid_list_count);
			// The player has been handed over to be closed: there is nothing below to ask.
			return;
		}
		vid_say("This is the only video in the folder");
	}
	// The D-pad's left and right, or the stick, skip: a tap by a step, held for longer steps.
	const int way = (held & INPUT_GAMEPAD_DPAD_LEFT) || pad->thumb_lx < -STICK_DEADZONE ? -1 :
		(held & INPUT_GAMEPAD_DPAD_RIGHT) || pad->thumb_lx > STICK_DEADZONE ? 1 : 0;
	PlayerInfo info;
	player_info(vid_player, &info);
	if (way) {
		double step = 0;
		if (way != vid_way_before) {
			const bool recent = vid_skip_way && now - vid_skip.held < VID_PILE_MS;
			if (!vid_skip.on) {
				// Just after a skip the player may not have got there yet: the next one goes on from where that one is going.
				vid_skip.to = recent && vid_state == PLAYER_SEEKING ? vid_skip.to : player_position(vid_player);
				vid_skip_from = vid_skip.to;
			}
			if (!recent || way != vid_skip_way)
				vid_skip_sum = 0;
			vid_skip_way = way;
			vid_skip.on = true;
			vid_skip.down = vid_skip.stepped = now;
			step = VID_SKIP_S;
		} else if (vid_skip.on && now - vid_skip.down > VID_HOLD_MS && now - vid_skip.stepped > VID_REPEAT_MS) {
			const uint64_t for_ms = now - vid_skip.down;
			step = for_ms > 4000 ? 6 * VID_SKIP_S : for_ms > 2000 ? 3 * VID_SKIP_S : VID_SKIP_S;
			vid_skip.stepped = now;
		}
		if (vid_skip.on) {
			const double before = vid_skip.to;
			vid_skip.to += way * step;
			if (info.duration > 0 && vid_skip.to > info.duration - 2)
				vid_skip.to = info.duration - 2;
			if (vid_skip.to < 0)
				vid_skip.to = 0;
			// What was really gone, so the start and the end of the video don't count past themselves.
			if ((vid_skip.to - before) * way > 0)
				vid_skip_sum += vid_skip.to - before;
			vid_skip.held = now;
		}
	}
	vid_way_before = way;
	if (vid_skip.on && now - vid_skip.held > VID_SETTLE_MS) {
		video_log("skip to %.1f s from %.1f s", vid_skip.to, player_position(vid_player));
		player_seek(vid_player, vid_skip.to);
		vid_skip.on = false;
	}
}

// Just after the screen is ready for the frame: the picture due is chosen, and the time drawing takes starts to count.
// Just before the screen is asked for: what was done since the last frame ended was the work before it.
static void vid_pre(void)
{
	// Every frame, so a change of the setting takes at once and leaving the video lets the downloads go on.
	torrent_hold(vid_on && tr_set.video_pause);
	vid_asked_us = vid_us();
	if (!vid_on || vid_frames <= 60 || !vid_end_us)
		return;
	const uint32_t pre = (uint32_t)(vid_asked_us - vid_end_us);
	vid_frames_counted++;
	if (pre > vid_pre_most_us)
		vid_pre_most_us = pre;
	vid_pre_slow += pre > 8000;
}

static void vid_pace(void)
{
	vid_frame_began_us = vid_us();
	if (vid_on && vid_frames > 60 && vid_frame_began_us - vid_asked_us > vid_wait_most_us)
		vid_wait_most_us = (uint32_t)(vid_frame_began_us - vid_asked_us);
	if (vid_on && vid_player && !vid_leaving)
		vid_state = video_next(vid_player, vid_frames++);
}

static void vid_pace_end(void)
{
	vid_end_us = vid_us();
	if (!vid_on || vid_frames <= 60)
		return;
	video_drawn(vid_frames, (uint32_t)(vid_end_us - vid_frame_began_us));
}

// ---- drawing

static void vid_clock_text(char *out, size_t out_bytes, double seconds)
{
	const unsigned s = seconds > 0 ? (unsigned)seconds : 0;
	if (s >= 3600)
		snprintf(out, out_bytes, "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
	else
		snprintf(out, out_bytes, "%u:%02u", s / 60, s % 60);
}

// The lines a subtitle makes at most max_w wide at a size, broken at spaces; returns how many.
static int vid_wrap(const char *text, float scale, int32_t max_w, char lines[VID_SUB_LINES][200])
{
	int count = 0;
	char current[200] = "";
	size_t at = 0;
	while (text[at] && count < VID_SUB_LINES) {
		// The next word, and whether a new line comes after it.
		char word[120];
		size_t length = 0;
		while (text[at] && text[at] != ' ' && text[at] != '\n') {
			if (length + 1 < sizeof word)
				word[length++] = text[at];
			at++;
		}
		word[length] = 0;
		const bool broken = text[at] == '\n';
		if (text[at])
			at++;
		char trial[320];
		snprintf(trial, sizeof trial, "%s%s%s", current, current[0] && length ? " " : "", word);
		if (current[0] && font_width_scaled(FONT_MEDIUM, scale, trial) > max_w) {
			snprintf(lines[count++], sizeof lines[0], "%s", current);
			snprintf(current, sizeof current, "%s", word);
		} else {
			snprintf(current, sizeof current, "%.199s", trial);
		}
		if (broken && count < VID_SUB_LINES) {
			snprintf(lines[count++], sizeof lines[0], "%s", current);
			current[0] = 0;
		}
	}
	if (current[0] && count < VID_SUB_LINES)
		snprintf(lines[count++], sizeof lines[0], "%s", current);
	return count;
}

// A subtitle, centred, its last line's baseline at bottom: white with a black edge. The lines sit close together.
static void vid_draw_subtitle(const char *text, int32_t bottom)
{
	const float scale = vid_sub_scale[vid_sub_size] * 1.15f;
	static char lines[VID_SUB_LINES][200];
	const int count = vid_wrap(text, scale, (int32_t)screen_w - 220, lines);
	size_t letters = 0;
	for (int i = 0; i < count; i++)
		letters += strlen(lines[i]);
	// A long text gets a lighter edge, so that the frame's glyphs stay within what can be drawn.
	static const int32_t edge[8][2] = { { -2, 0 }, { 2, 0 }, { 0, -2 }, { 0, 2 }, { -2, -2 }, { 2, 2 }, { -2, 2 }, { 2, -2 } };
	const int edges = letters > 110 ? 4 : 8;
	const int32_t step = (int32_t)(40.0f * scale / 1.15f * 0.9f);
	for (int i = 0; i < count; i++) {
		const int32_t width = font_width_scaled(FONT_MEDIUM, scale, lines[i]);
		const int32_t x = ((int32_t)screen_w - width) / 2, y = bottom - (count - 1 - i) * step;
		for (int e = 8 - edges; e < 8; e++)
			txt_scaled(x + edge[e][0], y + edge[e][1], FONT_MEDIUM, scale, 0xFF000000, lines[i]);
		txt_scaled(x, y, FONT_MEDIUM, scale, 0xFFFFFFFF, lines[i]);
	}
}

// A line of text with a black shadow, left at x.
static void vid_shadowed(int32_t x, int32_t baseline, int font, float scale, uint32_t argb, const char *text)
{
	txt_scaled(x + 1, baseline + 1, font, scale, 0xB0000000, text);
	txt_scaled(x, baseline, font, scale, argb, text);
}

// The same on a menu: the options or the choices of one, in the flyout menus' style, in the middle of the screen.
static void vid_draw_menu(const char *title, const FlyItem *items, int count, int chosen, int32_t width, const Hint *hints,
	int hint_count, float menu_e)
{
	enum { VISIBLE = 9 };
	static int first;
	// With nothing chosen (the details) the list stays at its top.
	const int at = chosen < 0 ? 0 : chosen;
	if (at < first)
		first = at;
	if (at >= first + VISIBLE)
		first = at - VISIBLE + 1;
	if (first > count - VISIBLE)
		first = count > VISIBLE ? count - VISIBLE : 0;
	const int shown = count < VISIBLE ? count : VISIBLE;
	const int32_t h = FLYOUT_TITLE + shown * FLYOUT_ROW;
	const int32_t x0 = ((int32_t)screen_w - width) / 2, y0 = ((int32_t)screen_h - h) / 2;
	const float keep_alpha = g_alpha;
	const int32_t keep_dy = g_dy;
	g_alpha = menu_e;
	g_dy = (int32_t)((1.0f - menu_e) * 30.0f);
	rect(0, -g_dy, (int32_t)screen_w, (int32_t)screen_h, 0xA0000000);
	rect(x0, y0, width, h, COLOR_ROW_BG);
	draw_flyout_title(title, x0, y0, width);
	popup_slide = 0.0f;
	draw_flyout_rows(items, first, shown, chosen, x0, y0 + FLYOUT_TITLE, width, menu_e);
	g_alpha = keep_alpha;
	g_dy = keep_dy;
	if (menu_e > 0.5f)
		hints_show_under(hints, hint_count, x0, y0 + h);
}

static void vid_value(char *out, size_t out_bytes, const char *text)
{
	fit_px(FONT_SMALL, text, 250, out, out_bytes);
}

static void vid_draw_options(void)
{
	FlyItem items[VID_ROWS];
	PlayerTrack tracks[PLAYER_TRACKS_MAX];
	int now = -1;
	char value[96];
	int count = player_subtitle_tracks(vid_player, tracks, &now);
	vid_value(value, sizeof value, !count ? "None in this video" : now < 0 ? "Off" : tracks[now].name);
	fly_set(&items[VID_ROW_SUBTITLES], "Subtitles", value, "", 0, -1);
	count = player_audio_tracks(vid_player, tracks, &now);
	vid_value(value, sizeof value, !count || now < 0 ? "No sound" : tracks[now].name);
	fly_set(&items[VID_ROW_SOUND], "Audio track", value, "", 0, -1);
	fly_set(&items[VID_ROW_PICTURE], "Picture size", vid_picture_names[vid_picture_size], "", 0, -1);
	fly_set(&items[VID_ROW_SUBSIZE], "Subtitle size", vid_sub_size_names[vid_sub_size], "", 0, -1);
	if (vid_sub_delay_q)
		snprintf(value, sizeof value, "%+.2f s", (double)vid_sub_delay_q * 0.25);
	else
		snprintf(value, sizeof value, "None");
	fly_set(&items[VID_ROW_SUBDELAY], "Subtitle delay", value, "", 0, -1);
	fly_set(&items[VID_ROW_AGAIN], "Start from the beginning", "", "", 0, -1);
	fly_set(&items[VID_ROW_DETAILS], "Details", "", "", 0, -1);
	static const Hint hints[] = { { ICON_A, false, "Select" }, { ICON_B, false, "Back" } };
	vid_draw_menu("Options", items, VID_ROWS, vid_menu_sel, 576, hints, 2, vid_menu_e);
}

static void vid_draw_pick(void)
{
	static const char *const titles[4] = { "Subtitles", "Audio track", "Picture size", "Subtitle size" };
	FlyItem items[PLAYER_TRACKS_MAX + 1];
	PlayerTrack tracks[PLAYER_TRACKS_MAX];
	int current = 0;
	const int count = vid_choices(vid_pick_row, tracks, &current);
	for (int i = 0; i < count && i < PLAYER_TRACKS_MAX + 1; i++) {
		const char *name = "";
		if (vid_pick_row == VID_ROW_SUBTITLES)
			name = i == 0 ? "Off" : tracks[i - 1].name;
		else if (vid_pick_row == VID_ROW_SOUND)
			name = tracks[i].name;
		else
			name = vid_pick_row == VID_ROW_PICTURE ? vid_picture_names[i] : vid_sub_size_names[i];
		fly_set(&items[i], name, i == current ? "Chosen" : "", "", 0, -1);
	}
	static const Hint hints[] = { { ICON_A, false, "Select" }, { ICON_B, false, "Back" } };
	vid_draw_menu(titles[vid_pick_row], items, count < PLAYER_TRACKS_MAX + 1 ? count : PLAYER_TRACKS_MAX + 1, vid_pick_sel, 576,
		hints, 2, vid_menu_e);
}

static void vid_draw_details(void)
{
	FlyItem items[8];
	PlayerInfo info;
	PlayerStats s;
	player_info(vid_player, &info);
	player_stats(vid_player, &s);
	char value[96], size[32];
	int n = 0;
	vid_value(value, sizeof value, vid_name);
	fly_set(&items[n++], "File", value, "", 0, -1);
	vid_clock_text(value, sizeof value, info.duration);
	fly_set(&items[n++], "Length", value, "", 0, -1);
	snprintf(value, sizeof value, "%dx%d  %s", info.width, info.height, info.video);
	fly_set(&items[n++], "Picture", value, "", 0, -1);
	apps_size(vid_file_size, size, sizeof size);
	fly_set(&items[n++], "Size", size, "", 0, -1);
	snprintf(value, sizeof value, "%.3f a second", info.frames_a_second);
	fly_set(&items[n++], "Frame rate", value, "", 0, -1);
	vid_value(value, sizeof value, info.audio[0] ? info.audio : "No sound");
	fly_set(&items[n++], "Sound", value, "", 0, -1);
	snprintf(value, sizeof value, "%u late, %u passed, %u errors", (unsigned)s.late, (unsigned)s.passed, (unsigned)s.errors);
	fly_set(&items[n++], "Pictures", value, "", 0, -1);
	snprintf(value, sizeof value, "ran out %u times", (unsigned)s.starved);
	fly_set(&items[n++], "Sound output", value, "", 0, -1);
	static const Hint hints[] = { { ICON_B, false, "Back" } };
	vid_draw_menu("Details", items, n, -1, 640, hints, 1, vid_menu_e);
}

// The bar over the picture: the name and where it is in the folder, how far it has got with a knob on the line, and the time left. It
// rises with its fade, and the line thickens while skipping, with a mark at the place the skip began.
static void vid_draw_bar(double position, double duration, double from, bool skipping)
{
	const float e = vid_osd_e;
	const int32_t w = (int32_t)screen_w, h = (int32_t)screen_h;
	// A shade from clear at the top to dark at the bottom, in many thin bands that don't overlap, along a smooth curve.
	enum { BANDS = 70, SHADE_H = 300 };
	for (int b = 0; b < BANDS; b++) {
		const float t = ((float)b + 0.5f) / (float)BANDS;
		const float curve = t * t * (3.0f - 2.0f * t);
		const uint32_t a = (uint32_t)(0xB0 * curve * e);
		const int32_t top = h - SHADE_H + SHADE_H * b / BANDS, bottom = h - SHADE_H + SHADE_H * (b + 1) / BANDS;
		rect(0, top, w, bottom - top, a << 24);
	}
	g_alpha = e;
	g_dy = (int32_t)((1.0f - e) * 26.0f);
	char title[FSX_NAME];
	char shown[FSX_NAME + 8];
	snprintf(title, sizeof title, "%s", vid_name);
	char *const dot = strrchr(title, '.');
	if (dot && strlen(dot) <= 6)
		*dot = 0;
	char place[48] = "";
	if (vid_list_count > 1)
		snprintf(place, sizeof place, "%d / %d", vid_list_at + 1, vid_list_count);
	const int32_t place_w = place[0] ? font_width_scaled(FONT_SMALL, 1.0f, place) + 24 : 0;
	fit_px(FONT_TAB, title, (int32_t)((float)(w - 2 * MARGIN_X - place_w) / 0.8f), shown, sizeof shown);
	vid_shadowed(MARGIN_X, h - 128, FONT_TAB, 0.8f, 0xFFFFFFFF, shown);
	if (place[0])
		vid_shadowed(w - MARGIN_X - place_w + 24, h - 128, FONT_SMALL, 1.0f, 0xFFB8C0C8, place);
	char at[16], length[16];
	vid_clock_text(at, sizeof at, position);
	vid_clock_text(length, sizeof length, duration);
	const float scale = 1.15f;
	const int32_t label_w = font_width_scaled(FONT_SMALL, scale, "0:00:00") + 10;
	const int32_t bx = MARGIN_X + label_w, bw = w - 2 * MARGIN_X - 2 * label_w, by = h - 96;
	const int32_t bh = 8 + (int32_t)(4.0f * vid_grow_e), track = by + 4 - bh / 2;
	vid_shadowed(MARGIN_X, by + 14, FONT_SMALL, scale, skipping ? accent_color : 0xFFFFFFFF, at);
	vid_shadowed(w - MARGIN_X - font_width_scaled(FONT_SMALL, scale, length), by + 14, FONT_SMALL, scale, 0xFFFFFFFF, length);
	rect(bx, track, bw, bh, 0x40FFFFFF);
	if (duration > 0) {
		const double part = position < duration ? position / duration : 1;
		rect(bx, track, (int32_t)((double)bw * (part < 0 ? 0 : part)), bh, accent_color);
		if (skipping) {
			const double began = from < duration ? from / duration : 1;
			rect(bx + (int32_t)((double)bw * (began < 0 ? 0 : began)) - 1, track - 5, 2, bh + 10, 0xB0FFFFFF);
		}
	}
	g_alpha = 1.0f;
	g_dy = 0;
}

static void vid_draw_centred(int32_t baseline, int font, float scale, uint32_t argb, const char *text)
{
	txt_scaled(((int32_t)screen_w - font_width_scaled(font, scale, text)) / 2, baseline, font, scale, argb, text);
}

// What the screen shows: while it comes in the dashboard goes to black, then the picture comes out of black.
static void vid_draw(void)
{
	if (!vid_on)
		return;
	const int32_t w = (int32_t)screen_w, h = (int32_t)screen_h;
	const uint64_t now = vid_now_ms();
	g_alpha = 1.0f;
	g_dx = g_dy = 0;
	if (vid_e < 0.5f) {
		const float a = vid_e * 2.0f;
		rect(0, 0, w, h, (uint32_t)(a * 255.0f) << 24);
		// The dashboard's hints go with the rest of it.
		hint_alpha = 1.0f - a;
		return;
	}
	rect(0, 0, w, h, 0xFF000000);
	const int size = vid_picture_size;
	video_draw(size);
	double position = 0, duration = 0;
	PlayerInfo info = { 0 };
	if (vid_player) {
		player_info(vid_player, &info);
		position = vid_skip.on ? vid_skip.to : player_position(vid_player);
		duration = info.duration;
	}
	const bool failed = vid_player && vid_state == PLAYER_FAILED;
	const bool opening = !vid_player || vid_state == PLAYER_OPENING;
	// The bar stays while something is going on, and goes after a few seconds of nothing. Under a menu it is out of the way:
	// the menu's button hints are where its title would be.
	const bool bar = vid_menu == VID_MENU_NONE && (vid_bar_pinned || now < vid_bar_until || failed || opening);
	vid_osd_e += ((bar ? 1.0f : 0.0f) - vid_osd_e) * 0.22f;
	if (vid_osd_e < 0.01f)
		vid_osd_e = 0.0f;
	vid_grow_e += ((vid_skip.on ? 1.0f : 0.0f) - vid_grow_e) * 0.25f;
	const bool number = vid_skip.on || (vid_skip_way && now - vid_skip.held < VID_PILE_MS);
	vid_skip_e += ((number ? 1.0f : 0.0f) - vid_skip_e) * 0.3f;
	if (vid_skip_e < 0.01f)
		vid_skip_e = 0.0f;
	vid_pause_e += ((vid_state == PLAYER_PAUSED && vid_menu == VID_MENU_NONE && !vid_skip.on ? 1.0f : 0.0f) - vid_pause_e) * 0.3f;
	if (vid_pause_e < 0.01f)
		vid_pause_e = 0.0f;
	// Going on from a pause: the play mark flares and fades.
	if (vid_prev_state == PLAYER_PAUSED && vid_state == PLAYER_PLAYING && vid_menu == VID_MENU_NONE)
		vid_flash = 1.0f;
	// The two marks share a place: the one that is over goes at once as the other comes.
	if (vid_flash > 0.0f && vid_state == PLAYER_PAUSED)
		vid_flash = 0.0f;
	if (vid_flash > 0.0f)
		vid_pause_e = 0.0f;
	vid_prev_state = (int)vid_state;
	vid_flash = vid_flash > 0.045f ? vid_flash - 0.045f : 0.0f;
	vid_msg_e += ((now < vid_message_until && vid_message[0] ? 1.0f : 0.0f) - vid_msg_e) * 0.28f;
	if (vid_msg_e < 0.01f)
		vid_msg_e = 0.0f;
	vid_menu_e += ((vid_menu != VID_MENU_NONE ? 1.0f : 0.0f) - vid_menu_e) * 0.35f;
	if (vid_menu_e < 0.01f)
		vid_menu_e = 0.0f;
	static char subtitle[1300];
	if (vid_player && !failed && vid_menu == VID_MENU_NONE && player_subtitle(vid_player, 1.0 / 59.94 - (double)vid_sub_delay_q * 0.25, subtitle, sizeof subtitle))
		vid_draw_subtitle(subtitle, h - 56 - (int32_t)(vid_osd_e * 134.0f));
	if (opening) {
		struct timespec t;
		clock_gettime(CLOCK_MONOTONIC, &t);
		const int phase = (int)(((int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000) / 350 % 3);
		char text[32];
		snprintf(text, sizeof text, "Opening%s", phase == 0 ? "." : phase == 1 ? ".." : "...");
		vid_draw_centred(h / 2, FONT_MEDIUM, 1.0f, 0xFFFFFFFF, text);
	} else if (failed) {
		char why[200];
		player_error(vid_player, why, sizeof why);
		vid_draw_centred(h / 2 - 20, FONT_MEDIUM, 1.0f, 0xFFFFFFFF, "This video can't be played");
		vid_draw_centred(h / 2 + 24, FONT_SMALL, 1.15f, 0xFFD0D6DC, why);
	} else {
		if (vid_state == PLAYER_SEEKING && now - vid_seeking_since > 500)
			vid_draw_centred(h / 2, FONT_MEDIUM, 1.0f, 0xFFFFFFFF, "Loading...");
		// The pause mark fades in at the top right, and the play mark that follows it fades out there.
		enum { MARK = 56 };
		const int32_t mark_x = w - MARGIN_X - MARK, mark_y = 52;
		if (vid_pause_e > 0.0f) {
			g_alpha = vid_pause_e;
			icon_draw(ICON_PAUSE, mark_x + 2, mark_y + 2, MARK, MARK, 0x90000000);
			icon_draw(ICON_PAUSE, mark_x, mark_y, MARK, MARK, 0xFFFFFFFF);
			g_alpha = 1.0f;
		}
		if (vid_flash > 0.0f) {
			g_alpha = vid_flash;
			icon_draw(ICON_PLAY, mark_x + 2, mark_y + 2, MARK, MARK, 0x90000000);
			icon_draw(ICON_PLAY, mark_x, mark_y, MARK, MARK, 0xFFFFFFFF);
			g_alpha = 1.0f;
		}
		if (vid_state == PLAYER_ENDED && vid_menu == VID_MENU_NONE && !vid_skip.on)
			vid_draw_centred(h / 2, FONT_MEDIUM, 1.0f, 0xFFFFFFFF, "Finished");
	}
	if (vid_osd_e > 0.0f && !failed)
		vid_draw_bar(position, duration, vid_skip_from, vid_skip.on);
	// The skip: only the seconds gone, near the left edge going back and near the right one going on, drifting out as it
	// fades in.
	if (vid_skip_e > 0.0f && !failed) {
		const bool back = vid_skip_way < 0;
		const unsigned seconds = (unsigned)((vid_skip_sum < 0 ? -vid_skip_sum : vid_skip_sum) + 0.5);
		char step[16];
		snprintf(step, sizeof step, "%c%u", back ? '-' : '+', seconds);
		const float sc = 1.4f;
		const int32_t tw = font_width_scaled(FONT_MEDIUM, sc, step);
		const int32_t drift = (int32_t)((1.0f - vid_skip_e) * 40.0f);
		const int32_t centre = back ? w / 12 + drift : w - w / 12 - drift;
		g_alpha = vid_skip_e;
		vid_shadowed(centre - tw / 2, h / 2 + 16, FONT_MEDIUM, sc, 0xFFFFFFFF, step);
		g_alpha = 1.0f;
	}
	if (vid_msg_e > 0.0f) {
		const int32_t mw = font_width_scaled(FONT_MEDIUM, 0.93f, vid_message) + 48;
		g_alpha = vid_msg_e;
		g_dy = -(int32_t)((1.0f - vid_msg_e) * 24.0f);
		ct_rrect((w - mw) / 2, 70, mw, 52, 26, 0xC0000000);
		vid_draw_centred(106, FONT_MEDIUM, 0.93f, 0xFFFFFFFF, vid_message);
		g_alpha = 1.0f;
		g_dy = 0;
	}
	if (vid_menu_e > 0.0f && vid_player) {
		if (vid_menu == VID_MENU_OPTIONS || vid_menu == VID_MENU_NONE)
			vid_draw_options();
		else if (vid_menu == VID_MENU_PICK)
			vid_draw_pick();
		else
			vid_draw_details();
	}
	// What the buttons do, in the strip at the bottom left like everywhere in the dashboard; it fades with the bar.
	if (vid_menu == VID_MENU_NONE && vid_osd_e > 0.02f) {
		static const Hint playing[] = { { ICON_LB, true, "Previous / next" }, { ICON_A, false, "Pause" },
			{ ICON_X, false, "Subtitles" }, { ICON_Y, false, "Options" }, { ICON_B, false, "Stop" } };
		static const Hint paused[] = { { ICON_LB, true, "Previous / next" }, { ICON_A, false, "Play" }, { ICON_X, false, "Subtitles" },
			{ ICON_Y, false, "Options" }, { ICON_B, false, "Stop" } };
		static const Hint stuck[] = { { ICON_B, false, "Back" } };
		hint_alpha = vid_osd_e;
		if (failed || opening)
			hints_show(stuck, 1);
		else
			hints_show(vid_state == PLAYER_PAUSED || vid_state == PLAYER_ENDED ? paused : playing, 5);
	}
	if (vid_e < 1.0f)
		rect(0, 0, w, h, (uint32_t)((1.0f - vid_e) * 2.0f * 255.0f) << 24);
}
