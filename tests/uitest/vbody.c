// The video screen on a PC: video_ui.h with a pretend player. Included after apps_ui.h by vrun.py, which makes the rest of the file
// from ui.c's start.

// ---- a pretend player and picture
struct Player { int unused; };
static struct {
	PlayerState state;
	double position, duration;
	int subtitle, audio;
	bool has_subtitle_text;
	int closing;
	int started;
} fake = { PLAYER_PLAYING, 600, 2700, 0, 0, true, 0, 0 };
static struct Player the_player;
static const char *const fake_subs[2] = { "English (subrip)", "Ukrainian (subrip)" };
static const char *const fake_sounds[2] = { "Ukrainian, ac3, 6 channels", "English, ac3, 6 channels" };

bool video_prepare(int buffers, uint32_t width, uint32_t height, char *why, size_t n) { (void)buffers; (void)width; (void)height; (void)why; (void)n; return true; }
void video_unprepare(void) { fprintf(stderr, "[video_unprepare]\n"); }
bool video_prepared(void) { return true; }
Player *video_start(const char *path, const char *language) { printf("video_start %s (%s)\n", path, language); fake.started++; return &the_player; }
void video_stop(Player *p) { (void)p; fake.closing = 2; printf("video_stop\n"); }
bool video_closing(void) { return false; }
bool video_finished(void) { if (fake.closing == 2) { fake.closing = 0; return true; } return false; }
PlayerState video_next(Player *p, uint32_t frame) { (void)p; (void)frame; if (fake.state == PLAYER_PLAYING) fake.position += 1.0 / 60.0; return fake.state; }
void video_draw(int size)
{
	// The picture: sixteen by nine, Fit or Fill the screen, Original a little smaller.
	if (size == VIDEO_ORIGINAL) {
		rect(160, 90, 960, 540, 0xFF2A4C5E);
		rect(380, 190, 520, 340, 0xFF5C8CA0);
		return;
	}
	rect(0, 0, 1280, 720, 0xFF2A4C5E);
	rect(380, 190, 520, 340, 0xFF5C8CA0);
	rect(0, 0, 300, 160, 0xFF8AA8B8);
}
bool video_has_picture(void) { return true; }
void video_forget_picture(void) {}
void video_drawn(uint32_t frame, uint32_t took) { (void)frame; (void)took; }
void video_pacing(VideoPacing *out) { memset(out, 0, sizeof *out); }
void video_pacing_reset(void) {}
void video_log(const char *format, ...) { va_list a; va_start(a, format); printf("log: "); vprintf(format, a); printf("\n"); va_end(a); }

PlayerState player_state(Player *p) { (void)p; return fake.state; }
void player_error(Player *p, char *out, size_t n) { (void)p; snprintf(out, n, "No decoder for this video (wmv3)."); }
void player_info(Player *p, PlayerInfo *info)
{
	(void)p;
	*info = (PlayerInfo){ 1280, 720, fake.duration, 23.976, "h264", "ac3, 6 channels, ukr", 6 };
}
void player_pause(Player *p, bool pause) { (void)p; fake.state = pause ? PLAYER_PAUSED : PLAYER_PLAYING; }
void player_seek(Player *p, double s) { (void)p; printf("seek %.1f\n", s); fake.position = s; }
double player_position(Player *p) { (void)p; return fake.position; }
bool player_subtitle(Player *p, double ahead, char *out, size_t n)
{
	(void)p; (void)ahead;
	if (fake.subtitle < 0 || !fake.has_subtitle_text)
		return false;
	snprintf(out, n, "I always tell people that the best way to start the day\nis a long walk, and a cup of tea.");
	return true;
}
void player_stats(Player *p, PlayerStats *s) { (void)p; memset(s, 0, sizeof *s); s->late = 3; s->decoded = 5000; s->shown = 4990; }
int player_audio_tracks(Player *p, PlayerTrack t[PLAYER_TRACKS_MAX], int *current)
{
	(void)p;
	for (int i = 0; i < 2; i++)
		snprintf(t[i].name, sizeof t[i].name, "%s", fake_sounds[i]);
	*current = fake.audio;
	return 2;
}
void player_set_audio(Player *p, int track) { (void)p; fake.audio = track; printf("audio %d\n", track); }
int player_subtitle_tracks(Player *p, PlayerTrack t[PLAYER_TRACKS_MAX], int *current)
{
	(void)p;
	for (int i = 0; i < 2; i++)
		snprintf(t[i].name, sizeof t[i].name, "%s", fake_subs[i]);
	*current = fake.subtitle;
	return 2;
}
void player_set_subtitle(Player *p, int track) { (void)p; fake.subtitle = track; printf("subtitle %d\n", track); }

static int xsdk_thread_set_priority(void *h, int32_t p, int32_t *prev) { (void)h; (void)p; if (prev) *prev = 0; return 0; }
#define XSDK_CURRENT_THREAD ((void *)0)
typedef struct { uint32_t missed, vblanks, longest_wait_us; } XsdkPresentStats;
static void xsdk_present_stats(XsdkPresentStats *s) { memset(s, 0, sizeof *s); }
static void ct_circle(int32_t cx, int32_t cy, int32_t r, uint32_t c)
{
	for (int32_t y = -r; y <= r; y += 2) {
		const int32_t half = (int32_t)sqrtf((float)(r * r - y * y));
		rect(cx - half, cy + y, 2 * half, 2, c);
	}
}
static void ct_rrect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t c)
{
	(void)r;
	rect(x + h / 4, y, w - h / 2, h, c);
	rect(x, y + h / 5, w, h - 2 * (h / 5), c);
}
enum { BUFFERS = 2 };

static int32_t draw_wrapped(int32_t x, int32_t y, int32_t w, int n, uint32_t c, const char *t, int per)
{ (void)w; (void)n; (void)per; txt_scaled(x, y + 20, FONT_MEDIUM, 0.93f, c, t); return y + 60; }
#include "video_ui.h"
#include "media_ui.h"

static char message[64];
static void vframes(int n, uint32_t buttons, int16_t stick, const char *shot)
{
	static uint32_t before;
	for (int i = 0; i < n; i++) {
		const INPUT_GAMEPAD pad = { buttons, stick };
		const uint32_t pressed = buttons & ~before;
		before = buttons;
		vid_tick();
		media_tick();
		if (app_screen != APP_NONE) {
			if (vid_on)
				vid_input(&pad, pressed & 1, pressed & 2);
			else if (app_screen == APP_MEDIA)
				(void)media_input(&pad, pressed & 1, pressed & 2, pressed & 4, pressed & 8);
			else
				(void)apps_input(&pad, pressed & 1, pressed & 2, pressed & 4, pressed & 8);
		}
		char path[64];
		if (shot && i == n - 1) {
			snprintf(path, sizeof path, "%s.draw", shot);
			out = fopen(path, "w");
		}
		vid_pace();
		apps_step();
		hint_strip_count = 0;
		hint_alpha = 1.0f;
		rect(0, 0, 1280, 720, theme.bg | 0xFF000000u);
		if (!(vid_on && vid_e >= 0.5f)) {
			draw_background();
			txt(1160, 54, 1, theme.text, "23:10");
			apps_draw();
		}
		vid_draw();
		hints_draw();
		vid_pace_end();
		if (out) {
			fclose(out);
			out = NULL;
		}
		usleep(15000);
	}
}
static void vpress(uint32_t b) { vframes(1, b, 0, NULL); vframes(2, 0, 0, NULL); }

int main(void)
{
	theme = (Theme){ 0xFF181D26, 0xFFF2F4F7, 0xFFA9B2BE, 0xFF808A98, 0xFF242C38, 0xFFE9EDF1, 0xFF303A48 };
	accent_color = 0xFF7AC143;
	sound_on = true;
	mkdir("game:", 0777);
	mkdir("hdd:", 0777);
	mkdir("hdd:/Videos", 0777);
	static const char *const names[] = { "Show.s01e01.720p.mkv", "Show.s01e02.720p.mkv", "Show.s01e03.720p.mp4", "notes.txt" };
	for (int i = 0; i < 4; i++) {
		char path[100];
		snprintf(path, sizeof path, "hdd:/Videos/%s", names[i]);
		FILE *const f = fopen(path, "w");
		fputs("x", f);
		fclose(f);
	}
	apps_open(APP_FILES);
	fm_go("hdd:/Videos", "");
	vframes(10, 0, 0, "v0explorer");
	int failures = 0;
#define CHECK(what, cond) do { const bool ok = (cond); printf("%s: %s\n", ok ? "ok  " : "FAIL", what); failures += !ok; } while (0)
	// A on the first video
	for (int i = 0; i < fm_count; i++)
		if (!strcmp(fm_list[i].name, "Show.s01e01.720p.mkv"))
			fm_tabs[fm_tab].sel = i;
	fake.state = PLAYER_OPENING;
	vpress(INPUT_GAMEPAD_A);
	CHECK("a video opens the screen", vid_on && fake.started == 1);
	CHECK("three videos in the list, on the first", vid_list_count == 3 && vid_list_at == 0);
	vframes(8, 0, 0, "v1fadingout");
	vframes(40, 0, 0, "v2opening");
	fake.state = PLAYER_PLAYING;
	fake.position = 754;
	vframes(12, 0, 0, "v3playing");
	vframes(320, 0, 0, "v4clean");
	CHECK("the bar goes by itself", vid_osd_e < 0.05f);
	vpress(INPUT_GAMEPAD_A);
	CHECK("A pauses", fake.state == PLAYER_PAUSED);
	vframes(30, 0, 0, "v5paused");
	vpress(INPUT_GAMEPAD_A);
	CHECK("A plays again", fake.state == PLAYER_PLAYING);
	// X: subtitles off and on
	vpress(INPUT_GAMEPAD_X);
	CHECK("X turns subtitles off", fake.subtitle == -1);
	vframes(20, 0, 0, "v5nosubs");
	vpress(INPUT_GAMEPAD_X);
	CHECK("X turns them on again", fake.subtitle == 0);
	// skipping: a tap goes ten seconds after the settling
	double before = fake.position;
	vframes(1, INPUT_GAMEPAD_DPAD_RIGHT, 0, NULL);
	vframes(1, 0, 0, NULL);
	vframes(25, 0, 0, "v6skip");
	CHECK("a tap skips ten seconds", fake.position >= before + 9.9);
	// the options
	vpress(INPUT_GAMEPAD_Y);
	CHECK("Y opens the options", vid_menu == VID_MENU_OPTIONS);
	vframes(15, 0, 0, "v7options");
	vpress(INPUT_GAMEPAD_A);
	CHECK("A on subtitles opens the choices", vid_menu == VID_MENU_PICK);
	vpress(INPUT_GAMEPAD_DPAD_DOWN);
	vframes(15, 0, 0, "v8pick");
	vpress(INPUT_GAMEPAD_A);
	CHECK("a choice applies and goes back", fake.subtitle == 1 && vid_menu == VID_MENU_OPTIONS);
	vpress(INPUT_GAMEPAD_DPAD_DOWN);
	vpress(INPUT_GAMEPAD_DPAD_RIGHT);
	CHECK("right on the sound changes it", fake.audio == 1);
	vpress(INPUT_GAMEPAD_DPAD_DOWN);
	vpress(INPUT_GAMEPAD_DPAD_RIGHT);
	CHECK("right on the picture size changes it", vid_picture_size == VIDEO_FILL);
	vpress(INPUT_GAMEPAD_DPAD_LEFT);
	vpress(INPUT_GAMEPAD_DPAD_DOWN);
	vpress(INPUT_GAMEPAD_DPAD_RIGHT);
	CHECK("the subtitle size changes", vid_sub_size == 2);
	vframes(15, 0, 0, "v9large");
	vpress(INPUT_GAMEPAD_DPAD_LEFT);
	vpress(INPUT_GAMEPAD_DPAD_DOWN);
	vpress(INPUT_GAMEPAD_DPAD_RIGHT);
	vpress(INPUT_GAMEPAD_DPAD_RIGHT);
	CHECK("right on the subtitle delay makes it later", vid_sub_delay_q == 2);
	vframes(10, 0, 0, "v9delay");
	vpress(INPUT_GAMEPAD_A);
	CHECK("A puts it back", vid_sub_delay_q == 0);
	vpress(INPUT_GAMEPAD_DPAD_DOWN);
	vpress(INPUT_GAMEPAD_DPAD_DOWN);
	vframes(10, 0, 0, "v9options_end");
	vpress(INPUT_GAMEPAD_A);
	CHECK("details", vid_menu == VID_MENU_DETAILS);
	vframes(15, 0, 0, "v10details");
	vpress(INPUT_GAMEPAD_B);
	CHECK("B goes back to the options", vid_menu == VID_MENU_OPTIONS);
	vpress(INPUT_GAMEPAD_B);
	CHECK("B closes them", vid_menu == VID_MENU_NONE && vid_on);
	// the next file
	vpress(INPUT_GAMEPAD_RIGHT_SHOULDER);
	CHECK("RB goes to the next file", vid_next_at == 1 || fake.started == 2);
	vframes(5, 0, 0, NULL);
	CHECK("the second file is playing", fake.started == 2 && vid_list_at == 1);
	vframes(40, 0, 0, "v11next");
	vpress(INPUT_GAMEPAD_LEFT_SHOULDER);
	vframes(5, 0, 0, NULL);
	CHECK("LB goes back", fake.started == 3 && vid_list_at == 0);
	// a failure
	fake.state = PLAYER_FAILED;
	vframes(40, 0, 0, "v12failed");
	fake.state = PLAYER_PLAYING;
	// original size and the picture
	vid_picture_size = VIDEO_ORIGINAL;
	vframes(5, 0, 0, NULL);
	vpress(INPUT_GAMEPAD_A);
	vframes(20, 0, 0, "v13original");
	vpress(INPUT_GAMEPAD_A);
	// the end: on to the next
	fake.state = PLAYER_ENDED;
	vframes(120, 0, 0, "v14ended");
	CHECK("the end goes on to the next file", fake.started == 4 && vid_list_at == 1);
	fake.state = PLAYER_PLAYING;
	// B leaves
	vpress(INPUT_GAMEPAD_B);
	vframes(10, 0, 0, "v15leaving");
	vframes(60, 0, 0, "v16back");
	CHECK("B leaves for the explorer", !vid_on && app_screen == APP_FILES);
	CHECK("the explorer is not handed the B", app_screen == APP_FILES);
	// ---- the Videos screen
	mkdir("hdd:/Metrodash", 0777);
	media_resume_note("hdd:/Videos", "Show.s01e02.720p.mkv", 300, 2700);
	apps_leave();
	apps_open(APP_MEDIA);
	for (int i = 0; i < 300 && !media_scanned; i++)
		vframes(1, 0, 0, NULL);
	vframes(20, 0, 0, "m0videos");
	CHECK("the search found the three videos", media_lib.video_count == 3);
	CHECK("sorted by name", media_lib.video_count && !strcmp(media_lib.videos[0].name, "Show.s01e01.720p.mkv"));
	CHECK("a place was kept for the second", media_resume_at("hdd:/Videos", "Show.s01e02.720p.mkv") > 0);
	const double kept = media_resume_at("hdd:/Videos", "Show.s01e02.720p.mkv");
	const int started = fake.started;
	CHECK("the videos tab starts at the folders", media_tab == MEDIA_TAB_VIDEOS && media_in < 0 && media_folders == 1);
	vframes(20, 0, 0, "m0folders");
	vpress(INPUT_GAMEPAD_A);
	CHECK("A opens the folder", media_in == 0 && media_list_count(MEDIA_TAB_VIDEOS) == 3);
	vframes(20, 0, 0, "m0videos");
	vpress(INPUT_GAMEPAD_DPAD_DOWN);
	vpress(INPUT_GAMEPAD_A);
	CHECK("A on a video with a place kept asks", media_menu == MM_RESUME && fake.started == started);
	vframes(20, 0, 0, "m1resume");
	fake.position = 0;
	vpress(INPUT_GAMEPAD_A);
	CHECK("Resume opens the video", vid_on && fake.started == started + 1 && vid_from_library);
	CHECK("with the folder's videos around it", vid_list_count == 3);
	vframes(60, 0, 0, NULL);
	CHECK("and starts it where it was left", fake.position >= kept - 0.5);
	vpress(INPUT_GAMEPAD_B);
	vframes(80, 0, 0, NULL);
	CHECK("B leaves for the Videos screen", !vid_on && app_screen == APP_MEDIA);
	vpress(INPUT_GAMEPAD_LEFT_SHOULDER);
	vframes(40, 0, 0, "m1continue");
	CHECK("the continue tab lists the one left part way", media_tab == MEDIA_TAB_CONTINUE && media_cont_count == 1 && !strcmp(media_cur()->name, "Show.s01e02.720p.mkv"));
	vpress(INPUT_GAMEPAD_Y);
	CHECK("its options have a fourth, to take it off", media_menu == MM_ITEM && media_menu_count() == 4);
	vframes(20, 0, 0, "m1continue_menu");
	vpress(INPUT_GAMEPAD_B);
	vpress(INPUT_GAMEPAD_RIGHT_SHOULDER);
	vpress(INPUT_GAMEPAD_Y);
	CHECK("Y opens the options", media_menu == MM_ITEM);
	vframes(20, 0, 0, "m2options");
	vpress(INPUT_GAMEPAD_DPAD_DOWN);
	vpress(INPUT_GAMEPAD_A);
	CHECK("play from the beginning", vid_on && fake.started == started + 2);
	vframes(40, 0, 0, NULL);
	CHECK("starts at the beginning", vid_pending_start == 0);
	vpress(INPUT_GAMEPAD_DPAD_DOWN);
	CHECK("down brings the bar up and keeps it", vid_bar_pinned);
	vpress(INPUT_GAMEPAD_DPAD_UP);
	CHECK("up takes it away", !vid_bar_pinned);
	vpress(INPUT_GAMEPAD_A);
	CHECK("pausing doesn't keep the bar", !vid_bar_pinned);
	vframes(30, 0, 0, "m7paused_quiet");
	vpress(INPUT_GAMEPAD_A);
	vpress(INPUT_GAMEPAD_B);
	vframes(80, 0, 0, NULL);
	// the settings
	vpress(INPUT_GAMEPAD_RIGHT_SHOULDER);
	vframes(40, 0, 0, "m5settings");
	CHECK("on the settings", media_tab == MEDIA_TAB_SETTINGS);
	const bool resume_before = vid_resume_on;
	vpress(INPUT_GAMEPAD_A);
	CHECK("A changes the setting", vid_resume_on != resume_before);
	vpress(INPUT_GAMEPAD_DPAD_DOWN);
	vpress(INPUT_GAMEPAD_A);
	CHECK("the picture size cycles", vid_picture_size == VIDEO_FILL);
	vpress(INPUT_GAMEPAD_DPAD_DOWN);
	vpress(INPUT_GAMEPAD_DPAD_DOWN);
	vpress(INPUT_GAMEPAD_DPAD_DOWN);
	vframes(40, 0, 0, "m5settings_end");
	CHECK("the last row is the play next one", media_setting_sel == MS_ROWS - 1);
	vpress(INPUT_GAMEPAD_LEFT_SHOULDER);
	vframes(40, 0, 0, NULL);
	// the explorer, at the file
	vpress(INPUT_GAMEPAD_X);
	vframes(40, 0, 0, "m6explorer");
	CHECK("X goes to the file explorer, at the folder", app_screen == APP_FILES && !strcmp(fm_tabs[fm_tab].path, "hdd:/Videos"));
	apps_leave();
	printf("FAILURES: %d\n", failures);
	return failures != 0;
}
