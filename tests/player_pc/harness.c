// The player on a PC: a pretend sound output taking a frame every 5.33 ms, and a pretend screen asking for the picture
// 60 times a second. With a video whose picture flashes when its sound beeps, it measures how far apart the two come
// out, and it checks that no picture is written over while the screen still has it.
//
//   harness FILE [--language eng] [--stereo] [--pause AT FOR] [--close AT] [--slow-store MS] [--slow-read MS]
//           [--stall AT FOR] [--limit S] [--slots N]

#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <libavutil/pixfmt.h>
#include <libavutil/log.h>

#include "fsx.h"
#include "player.h"
#include "xsdk/audio.h"
#include "xsdk/thread.h"

enum { EVENTS = 4000 };

static double now_s(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

// ---- the sound output

static struct {
	pthread_mutex_t lock;
	pthread_cond_t changed;
	pthread_t thread;
	bool open, stop;
	uint32_t ahead, queued, taken, silent;
	float frames[XSDK_AUDIO_FRAMES_AHEAD_MAX + 1][XSDK_AUDIO_FRAME_FLOATS];
} audio = { .lock = PTHREAD_MUTEX_INITIALIZER, .changed = PTHREAD_COND_INITIALIZER };

static bool stereo;
static double beeps[EVENTS];
static int beep_count;
// The last time sound at all came out, and the peaks of each channel.
static double last_loud = -10;
static float peaks[6];
static int out_of_range;

static void hear(const float *frame, double at)
{
	for (int c = 0; c < 6; c++)
		for (int i = 0; i < 256; i++) {
			const float v = fabsf(frame[c * 256 + i]);
			if (v > peaks[c])
				peaks[c] = v;
			if (!(v <= 1.0f))
				out_of_range++;
		}
	// The beep is in front left, or in the centre of a surround track.
	for (int i = 0; i < 256; i++)
		if (fabsf(frame[i]) > 0.1f || fabsf(frame[2 * 256 + i]) > 0.1f) {
			const double t = at + i / 48000.0;
			if (t - last_loud > 0.3 && beep_count < EVENTS)
				beeps[beep_count++] = t;
			last_loud = t;
		}
}

static void *driver(void *unused)
{
	(void)unused;
	struct timespec next;
	clock_gettime(CLOCK_MONOTONIC, &next);
	for (;;) {
		next.tv_nsec += 5333333;
		if (next.tv_nsec >= 1000000000) {
			next.tv_nsec -= 1000000000;
			next.tv_sec++;
		}
		clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
		pthread_mutex_lock(&audio.lock);
		if (audio.stop) {
			pthread_mutex_unlock(&audio.lock);
			return NULL;
		}
		if (audio.queued != audio.taken) {
			// The time it was due, whatever the PC's lateness in waking.
			hear(audio.frames[audio.taken % (audio.ahead + 1)], (double)next.tv_sec + (double)next.tv_nsec / 1e9);
			audio.taken++;
		} else if (audio.queued) {
			audio.silent++;
		}
		pthread_cond_broadcast(&audio.changed);
		pthread_mutex_unlock(&audio.lock);
	}
}

NTSTATUS xsdk_audio_open(uint32_t ahead)
{
	audio.ahead = ahead;
	audio.queued = audio.taken = audio.silent = 0;
	audio.stop = false;
	audio.open = true;
	pthread_create(&audio.thread, NULL, driver, NULL);
	return STATUS_SUCCESS;
}

NTSTATUS xsdk_audio_next_frame(uint32_t timeout_ms, float **frame)
{
	struct timespec until;
	clock_gettime(CLOCK_REALTIME, &until);
	until.tv_nsec += (long)timeout_ms % 1000 * 1000000;
	until.tv_sec += timeout_ms / 1000 + until.tv_nsec / 1000000000;
	until.tv_nsec %= 1000000000;
	pthread_mutex_lock(&audio.lock);
	while (audio.open && audio.queued - audio.taken >= audio.ahead)
		if (pthread_cond_timedwait(&audio.changed, &audio.lock, &until)) {
			pthread_mutex_unlock(&audio.lock);
			return STATUS_IO_TIMEOUT;
		}
	*frame = audio.frames[audio.queued % (audio.ahead + 1)];
	const bool open = audio.open;
	pthread_mutex_unlock(&audio.lock);
	return open ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;
}

void xsdk_audio_queue_frame(void)
{
	pthread_mutex_lock(&audio.lock);
	audio.queued++;
	pthread_mutex_unlock(&audio.lock);
}

void xsdk_audio_stats(XsdkAudioStats *s)
{
	pthread_mutex_lock(&audio.lock);
	*s = (XsdkAudioStats){ .played = audio.taken, .silent = audio.silent };
	pthread_mutex_unlock(&audio.lock);
}

NTSTATUS xsdk_audio_close(void)
{
	pthread_mutex_lock(&audio.lock);
	if (!audio.open) {
		pthread_mutex_unlock(&audio.lock);
		return STATUS_INVALID_HANDLE;
	}
	audio.open = false;
	audio.stop = true;
	pthread_cond_broadcast(&audio.changed);
	pthread_mutex_unlock(&audio.lock);
	pthread_join(audio.thread, NULL);
	return STATUS_SUCCESS;
}

NTSTATUS xsdk_audio_speakers(XsdkAudioSpeakers *speakers)
{
	*speakers = stereo ? XSDK_AUDIO_SPEAKERS_STEREO : XSDK_AUDIO_SPEAKERS_SURROUND;
	return STATUS_SUCCESS;
}

NTSTATUS xsdk_thread_move(uint32_t thread)
{
	(void)thread;
	return STATUS_SUCCESS;
}

NTSTATUS xsdk_thread_set_priority(HANDLE thread, int32_t priority, int32_t *previous)
{
	(void)thread;
	(void)priority;
	(void)previous;
	return STATUS_SUCCESS;
}

// ---- reading, slowed or stopped on request

static int slow_read_ms;
static double stall_at = -1, stall_for, began;

int64_t test_read(FsxFile file, uint64_t offset, void *buffer, size_t len)
{
	if (slow_read_ms)
		usleep((useconds_t)slow_read_ms * 1000);
	while (stall_at >= 0 && now_s() - began > stall_at && now_s() - began < stall_at + stall_for)
		usleep(5000);
	return fsx_read(file, offset, buffer, len);
}

// ---- the screen

static int slow_store_ms;
static int slot_luma[PLAYER_SLOTS_MAX];
// In a numbered video, the frame's number, written in 16 black or white squares along the top.
static int slot_number[PLAYER_SLOTS_MAX];
// Slots the screen has been given and not yet released.
static int held[PLAYER_SLOTS_MAX];
static int overwritten;

static bool store(void *context, int slot, const AVFrame *f, char *why, size_t why_bytes)
{
	(void)context;
	if (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P) {
		snprintf(why, why_bytes, "format not supported");
		return false;
	}
	if (__atomic_load_n(&held[slot], __ATOMIC_SEQ_CST))
		__atomic_add_fetch(&overwritten, 1, __ATOMIC_SEQ_CST);
	long sum = 0, n = 0;
	for (int y = 0; y < f->height; y += 4)
		for (int x = 0; x < f->width; x += 4, n++)
			sum += f->data[0][y * f->linesize[0] + x];
	slot_luma[slot] = (int)(sum / n);
	int number = 0;
	for (int bit = 0; bit < 16 && bit * 20 + 10 < f->width; bit++)
		number |= (f->data[0][10 * f->linesize[0] + bit * 20 + 10] > 128) << bit;
	slot_number[slot] = number;
	if (slow_store_ms)
		usleep((useconds_t)slow_store_ms * 1000);
	return true;
}

int main(int argc, char **argv)
{
	const char *language = "";
	// shows_after: what the player is told of a screen's delay; the flashes then come that much before the beeps.
	double pause_at = -1, pause_for = 0, close_at = -1, limit = 120, shows_after = 0;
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
	unsigned seed = 1;
	for (int i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "--language"))
			language = argv[++i];
		else if (!strcmp(argv[i], "--stereo"))
			stereo = true;
		else if (!strcmp(argv[i], "--pause"))
			pause_at = atof(argv[++i]), pause_for = atof(argv[++i]);
		else if (!strcmp(argv[i], "--close"))
			close_at = atof(argv[++i]);
		else if (!strcmp(argv[i], "--slow-store"))
			slow_store_ms = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--slow-read"))
			slow_read_ms = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--stall"))
			stall_at = atof(argv[++i]), stall_for = atof(argv[++i]);
		else if (!strcmp(argv[i], "--limit"))
			limit = atof(argv[++i]);
		else if (!strcmp(argv[i], "--slots"))
			slots = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--ahead"))
			shows_after = atof(argv[++i]);
		else if (!strcmp(argv[i], "--seek") || !strcmp(argv[i], "--audio") || !strcmp(argv[i], "--sub")) {
			// s: a place; a: the sound track; t: the subtitle track
			todo[todos].what = argv[i][2] == 'a' ? 'a' : argv[i][3] == 'e' ? 's' : 't';
			todo[todos].at = atof(argv[++i]);
			todo[todos].to = atof(argv[++i]);
			todo[todos++].done = false;
		} else if (!strcmp(argv[i], "--numbered"))
			numbered = true;
		else if (!strcmp(argv[i], "--subs"))
			check_subs = true;
		else if (!strcmp(argv[i], "--chaos"))
			seed = (unsigned)atoi(argv[++i]), chaos = atof(argv[++i]);
	}
	av_log_set_level(AV_LOG_FATAL);
	began = now_s();
	const PlayerScreen screen = { store, NULL, slots };
	Player *const p = player_open(argv[1], language, &screen);
	if (!p)
		return 2;
	static double flashes[EVENTS];
	// How far back the position has ever stepped, and the longest between two pictures once playing, pauses left out.
	double furthest = 0, back = 0, picture_at = -1, longest_gap = 0;
	int flash_count = 0, current = -1, retiring[3] = { -1, -1, -1 }, last_luma = 0;
	int moved_while_paused = 0;
	double paused_position = -1, started_at = -1;
	bool paused = false;
	struct timespec tick;
	clock_gettime(CLOCK_MONOTONIC, &tick);
	PlayerState state = PLAYER_OPENING;
	// Since when it has been playing without anything done to it; pictures and subtitles are checked after a moment.
	double steady_since = -1, next_chaos = 0.5, chaos_over_at = -1, position_then = 0;
	int pictures_checked = 0, pictures_wrong = 0, subs_checked = 0, subs_wrong = 0, acts = 0;
	double worst_picture = 0;
	char sub_example[200] = "";
	// A place being gone to: what was asked, from where, and when.
	double asked = -1, asked_from = 0, asked_at = 0;
	srand(seed);
	for (;;) {
		tick.tv_nsec += 16666667;
		if (tick.tv_nsec >= 1000000000) {
			tick.tv_nsec -= 1000000000;
			tick.tv_sec++;
		}
		clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &tick, NULL);
		const double t = now_s() - began;
		// A slot stays the screen's for two more refreshes after another takes its place.
		if (retiring[2] >= 0) {
			__atomic_store_n(&held[retiring[2]], 0, __ATOMIC_SEQ_CST);
			player_release(p, retiring[2]);
		}
		retiring[2] = retiring[1];
		retiring[1] = retiring[0];
		retiring[0] = -1;
		// What's asked for, by the list or at random.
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
			printf("after %d random acts: went on %.2f s in 2 s%s\n", acts, moved, moved > 1.7 && moved < 2.3 ? "" : "  STUCK");
			break;
		}

		const int slot = player_picture(p, shows_after);
		const PlayerState playing = player_state(p);
		if (playing != PLAYER_PLAYING)
			steady_since = -1;
		else if (steady_since < 0)
			steady_since = t;
		if (asked >= 0 && playing != PLAYER_SEEKING && playing != PLAYER_OPENING) {
			printf("asked %.2f from %.2f: at %.2f after %.0f ms\n", asked, asked_from, player_position(p), (t - asked_at) * 1000);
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
				if (due && there)
					snprintf(sub_example, sizeof sub_example, "%s", text);
				if (!right && subs_wrong < 4)
					printf("subtitle at %.2f: '%s'\n", at, text);
			}
		}
		if (slot >= 0 && slot != current) {
			retiring[0] = current;
			current = slot;
			__atomic_store_n(&held[slot], 1, __ATOMIC_SEQ_CST);
			if (started_at < 0)
				started_at = t;
			if (picture_at >= 0 && t - picture_at > longest_gap)
				longest_gap = t - picture_at;
			picture_at = t;
			// A numbered video's picture of a whole second counts as its flash.
			if (numbered && playing == PLAYER_PLAYING && !chaos && slot_number[slot] % 25 == 0 && flash_count < EVENTS)
				flashes[flash_count++] = now_s();
			if (slot_luma[slot] > 150 && last_luma <= 150 && flash_count < EVENTS)
				flashes[flash_count++] = now_s();
			last_luma = slot_luma[slot];
			if (numbered && playing == PLAYER_PLAYING && steady_since >= 0 && t - steady_since > 0.2) {
				const double off = slot_number[slot] / 25.0 - (player_position(p) + shows_after);
				pictures_checked++;
				pictures_wrong += fabs(off) > 0.06;
				if (fabs(off) > fabs(worst_picture))
					worst_picture = off;
			}
		}
		if (pause_at >= 0 && !paused && t >= pause_at && t < pause_at + pause_for) {
			player_pause(p, true);
			paused = true;
		} else if (paused && !chaos && t >= pause_at + pause_for) {
			if (fabs(player_position(p) - paused_position) > 0.001)
				moved_while_paused = 1;
			player_pause(p, false);
			paused = false;
		}
		// Still once the sound already handed over has played out.
		// Going somewhere while paused sets a new place to stay at.
		if (player_state(p) == PLAYER_SEEKING)
			paused_position = -1;
		if (paused && paused_position < 0 && t >= pause_at + 0.2 && player_state(p) == PLAYER_PAUSED)
			paused_position = player_position(p);
		if (paused)
			picture_at = -1;
		const double position_now = player_position(p);
		if (furthest - position_now > back)
			back = furthest - position_now;
		if (position_now > furthest)
			furthest = position_now;
		state = player_state(p);
		bool more = chaos > 0;
		for (int i = 0; i < todos; i++)
			more |= !todo[i].done;
		if ((state == PLAYER_ENDED && !more) || state == PLAYER_FAILED || (close_at >= 0 && t >= close_at) || t > limit)
			break;
	}
	PlayerInfo info;
	PlayerStats stats;
	player_info(p, &info);
	player_stats(p, &stats);
	const double position = player_position(p), took = now_s() - began;
	char why[200] = "";
	player_error(p, why, sizeof why);
	PlayerTrack tracks[PLAYER_TRACKS_MAX];
	int which = 0;
	int n = player_audio_tracks(p, tracks, &which);
	printf("sound tracks:");
	for (int i = 0; i < n; i++)
		printf(" %s[%s]", i == which ? "*" : "", tracks[i].name);
	n = player_subtitle_tracks(p, tracks, &which);
	printf("\nsubtitle tracks:");
	for (int i = 0; i < n; i++)
		printf(" %s[%s]", i == which ? "*" : "", tracks[i].name);
	printf("\nseeks %u, failed %u, last took %u ms\n", stats.seeks, stats.seeks_failed, stats.seek_ms);
	if (pictures_checked)
		printf("pictures against the time: %d checked, %d off by over 60 ms, worst %.0f ms%s\n", pictures_checked,
			pictures_wrong, worst_picture * 1000, pictures_wrong ? "  WRONG PICTURES" : "");
	if (subs_checked)
		printf("subtitles: %d looks, %d wrong, e.g. '%s'%s\n", subs_checked, subs_wrong, sub_example,
			subs_wrong * 50 > subs_checked ? "  WRONG SUBTITLES" : "");
	const double closing = now_s();
	player_close(p);
	printf("state %s%s%s, position %.2f of %.2f, %.2f s (first picture after %.2f), close %.0f ms\n",
		(const char *[]){ "opening", "seeking", "playing", "paused", "ended", "failed" }[state], why[0] ? ": " : "", why, position,
		info.duration, took, started_at, (now_s() - closing) * 1000);
	printf("%dx%d %s %.3f fps; sound '%s' as %d\n", info.width, info.height, info.video, info.frames_a_second, info.audio,
		info.audio_channels);
	printf("decoded %u shown %u late %u passed %u errors %u starved %u; picture behind: most %d ms; silent frames %u\n",
		stats.decoded, stats.shown, stats.late, stats.passed, stats.errors, stats.starved, stats.most_behind_ms, audio.silent);
	printf("peaks %.2f %.2f %.2f %.2f %.2f %.2f, out of range %d, overwritten %d%s\n", peaks[0], peaks[1], peaks[2],
		peaks[3], peaks[4], peaks[5], out_of_range, overwritten, moved_while_paused ? ", MOVED WHILE PAUSED" : "");
	printf("longest between pictures %.0f ms; position stepped back at most %.0f ms\n", longest_gap * 1000, back * 1000);
	if (flash_count && beep_count) {
		double least = 1e9, most = -1e9, sum = 0;
		int matched = 0;
		for (int i = 0; i < flash_count; i++) {
			double best = 1e9;
			for (int j = 0; j < beep_count; j++)
				if (fabs(flashes[i] - beeps[j]) < fabs(best))
					best = flashes[i] - beeps[j];
			if (fabs(best) < 0.4 && fabs(best) > 0.025 && numbered)
				printf("apart: %.0f ms at %.2f s\n", best * 1000, flashes[i] - began);
			if (fabs(best) < 0.4) {
				matched++;
				sum += best;
				least = best < least ? best : least;
				most = best > most ? best : most;
			}
		}
		printf("sync: %d flashes, %d beeps, %d matched; picture after sound by %.0f to %.0f ms, mean %.0f\n", flash_count,
			beep_count, matched, least * 1000, most * 1000, matched ? sum / matched * 1000 : 0);
	}
	return overwritten || out_of_range || moved_while_paused;
}
