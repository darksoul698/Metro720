// ---- box art from XboxUnity (xboxunity.net)
//
// Included once by main.c. XboxUnity has covers people have uploaded, by title ID, as the whole case laid flat (back,
// spine, front; 900x600). The front is cut out, without its Xbox 360 banner, and saved as a file that needs no decoding.
// The list comes from xboxunity.net/api/Covers and the pictures from assets.xboxunity.net: the website's own addresses
// moved to HTTPS, which the dashboard can't speak, and these still answer over HTTP.
// Which picture a game shows: the user's own (".cc"); else XboxUnity's (".xu") unless the user asked for the Xbox Live
// one (".xl"); else Xbox Live's (".jpg"). ".xum" marks an XboxUnity cover the user picked, ".xun" a game it has none for.

enum {
	// The small art's size; the featured tile's is twice that.
	COVER_ART_W = 224,
	COVER_ART_H = 265,
	CUSTOM_COVER_MAX = 12 * 1024 * 1024,
	UNITY_MAX_LIST = 128 * 1024,
	UNITY_MAX_WRAP = 3 * 1024 * 1024,
	UNITY_MAX_SIDE = 2048,
	UNITY_COVERS = 96,
	UNITY_HEADER = 8,
	UNITY_SMALL_BYTES = COVER_ART_W * COVER_ART_H * 3,
	UNITY_BIG_BYTES = COVER_ART_W * 2 * COVER_ART_H * 2 * 3,
};

static const char unity_magic[UNITY_HEADER] = { 'M', 'D', 'X', 'U', 'A', 'R', 'T', '1' };

// A saved cover: RGB pixels, the small art then the featured tile's.
typedef struct {
	uint8_t small[UNITY_SMALL_BYTES];
	uint8_t big[UNITY_BIG_BYTES];
} UnityArt;

typedef struct {
	uint32_t id;
	int official, rating, size;
	char date[11];
} UnityCover;

// Held while a game's cover files are changed: the downloading threads and the frame loop both do.
static pthread_mutex_t unity_lock = PTHREAD_MUTEX_INITIALIZER;
// Set when a game's art has changed on the drive; the frame loop takes it and has the cover loaded again.
static int unity_changed[MAX_GAMES];

static void unity_mark_changed(uint32_t title_id)
{
	for (uint32_t i = 0; i < game_count; i++)
		if (games[i].title_id == title_id)
			__atomic_store_n(&unity_changed[i], 1, __ATOMIC_RELEASE);
}

// Homebrew shares made-up title IDs, which would bring some other program's cover.
static bool unity_wanted(const Game *game)
{
	return has_online_name(game) && (game->title_id >> 16) != 0xFFED && (game->title_id >> 16) != 0xFFFE;
}

static bool unity_marked(uint32_t title_id, const char *extension)
{
	char path[64];
	cover_path(title_id, extension, path, sizeof path);
	return file_exists(path);
}

static void unity_mark(uint32_t title_id, const char *extension)
{
	char path[64];
	cover_path(title_id, extension, path, sizeof path);
	const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	if (fd >= 0)
		close(fd);
}

static void unity_unmark(uint32_t title_id, const char *extension)
{
	if (!unity_marked(title_id, extension))
		return;
	char path[64];
	cover_path(title_id, extension, path, sizeof path);
	(void)unlink(path);
}

// The value of "key" between from and end, as text, with anything but plain printable characters left out.
static bool unity_field(const char *from, const char *end, const char *key, char *out, size_t out_bytes)
{
	const char *at = strstr(from, key);
	out[0] = 0;
	if (!at || at >= end)
		return false;
	at += strlen(key);
	if (*at == '"')
		at++;
	size_t n = 0;
	while (*at && *at != '"' && *at != ',' && *at != '}' && n + 1 < out_bytes) {
		if (*at >= 0x20 && *at < 0x7F && *at != '\\')
			out[n++] = *at;
		at++;
	}
	out[n] = 0;
	return true;
}

// Official covers first, then the best rated, then the biggest file.
static int unity_compare(const void *a, const void *b)
{
	const UnityCover *const x = a, *const y = b;
	if (x->official != y->official)
		return y->official - x->official;
	if (x->rating != y->rating)
		return y->rating - x->rating;
	return x->size < y->size ? 1 : x->size > y->size ? -1 : 0;
}

// The covers XboxUnity has for a title, best first: how many, or -1 if it couldn't be asked.
static int unity_list(uint32_t title_id, UnityCover *covers, int most)
{
	if (!title_id)
		return 0;
	char url[80];
	snprintf(url, sizeof url, "/api/Covers/%08X", (unsigned)title_id);
	uint8_t *body = NULL;
	size_t length = 0;
	const int result = http_get("xboxunity.net", url, UNITY_MAX_LIST, &body, &length);
	if (result < 0)
		return -1;
	if (result != 0)
		return 0;
	// The body is followed by a zero byte (http_get).
	const char *const text = (const char *)body;
	// A list, empty for a title with none. Anything else isn't to be taken for "none".
	if (text[0] != '[') {
		free(body);
		return -1;
	}
	static const char first[] = "\"titleid\":";
	int count = 0;
	for (const char *at = strstr(text, first); at && count < most;) {
		const char *const next = strstr(at + sizeof first - 1, first);
		const char *const end = next ? next : text + length;
		char value[24], link[96];
		UnityCover *const c = &covers[count];
		memset(c, 0, sizeof *c);
		// The cover's number is the last part of its picture's address; only the number is used.
		if (unity_field(at, end, "\"url\":", link, sizeof link)) {
			const char *const slash = strrchr(link, '/');
			if (slash)
				c->id = (uint32_t)strtoul(slash + 1, NULL, 10);
		}
		if (unity_field(at, end, "\"official\":", value, sizeof value))
			c->official = value[0] == 't';
		if (unity_field(at, end, "\"rating\":", value, sizeof value))
			c->rating = atoi(value);
		if (unity_field(at, end, "\"filesize\":", value, sizeof value))
			c->size = atoi(value);
		(void)unity_field(at, end, "\"uploaddate\":", c->date, sizeof c->date);
		if (c->id)
			count++;
		at = next;
	}
	free(body);
	qsort(covers, (size_t)count, sizeof *covers, unity_compare);
	return count;
}

// A picture from XboxUnity decoded, as RGBA for stbi_image_free; NULL if it isn't one of a sensible size.
static unsigned char *unity_decode(const uint8_t *data, size_t length, int *w, int *h)
{
	int channels = 0;
	if (!stbi_info_from_memory(data, (int)length, w, h, &channels) || *w < 100 || *h < 100 || *w > UNITY_MAX_SIDE ||
		*h > UNITY_MAX_SIDE)
		return NULL;
	return stbi_load_from_memory(data, (int)length, w, h, &channels, 4);
}

// The front of the case, without its banner, scaled to fill dw by dh RGB pixels. A picture that isn't wider than it is tall
// isn't a whole case, and is used as it is.
static void unity_front(const unsigned char *rgba, int w, int h, int dw, int dh, uint8_t *out)
{
	float left = 0.0f, top = 0.0f, width = (float)w, height = (float)h;
	if (w * 10 > h * 12) {
		left = (float)w * 477.0f / 900.0f;
		width = (float)w - left;
		// The banner is the same part of the front as the 40 rows of 300 in Xbox Live's art.
		top = (float)h * 80.0f / 600.0f;
		height = (float)h - top;
	}
	if (width * (float)dh > height * (float)dw) {
		const float cut = height * (float)dw / (float)dh;
		left += (width - cut) * 0.5f;
		width = cut;
	} else {
		const float cut = width * (float)dh / (float)dw;
		top += (height - cut) * 0.5f;
		height = cut;
	}
	const float step = width / (float)dw;
	// Shrinking: the mean of a grid of samples. Otherwise between the four nearest pixels.
	int n = step > 1.2f ? (int)(step + 0.999f) : 0;
	n = n > 6 ? 6 : n;
	for (int y = 0; y < dh; y++) {
		for (int x = 0; x < dw; x++) {
			uint8_t *const to = out + ((size_t)y * (size_t)dw + (size_t)x) * 3;
			if (n) {
				uint32_t sum[3] = { 0, 0, 0 };
				for (int j = 0; j < n; j++) {
					for (int k = 0; k < n; k++) {
						int sx = (int)(left + ((float)x + ((float)k + 0.5f) / (float)n) * step);
						int sy = (int)(top + ((float)y + ((float)j + 0.5f) / (float)n) * step);
						sx = sx < 0 ? 0 : sx >= w ? w - 1 : sx;
						sy = sy < 0 ? 0 : sy >= h ? h - 1 : sy;
						const unsigned char *const p = rgba + ((size_t)sy * (size_t)w + (size_t)sx) * 4;
						sum[0] += p[0];
						sum[1] += p[1];
						sum[2] += p[2];
					}
				}
				for (int c = 0; c < 3; c++)
					to[c] = (uint8_t)(sum[c] / (uint32_t)(n * n));
			} else {
				float fx = left + ((float)x + 0.5f) * step - 0.5f;
				float fy = top + ((float)y + 0.5f) * step - 0.5f;
				fx = fx < 0.0f ? 0.0f : fx > (float)(w - 1) ? (float)(w - 1) : fx;
				fy = fy < 0.0f ? 0.0f : fy > (float)(h - 1) ? (float)(h - 1) : fy;
				const int x0 = (int)fx, y0 = (int)fy;
				const int x1 = x0 + 1 < w ? x0 + 1 : x0, y1 = y0 + 1 < h ? y0 + 1 : y0;
				const int ax = (int)((fx - (float)x0) * 256.0f), ay = (int)((fy - (float)y0) * 256.0f);
				const unsigned char *const above = rgba + (size_t)y0 * (size_t)w * 4;
				const unsigned char *const below = rgba + (size_t)y1 * (size_t)w * 4;
				for (int c = 0; c < 3; c++) {
					const int t = above[x0 * 4 + c] * (256 - ax) + above[x1 * 4 + c] * ax;
					const int b = below[x0 * 4 + c] * (256 - ax) + below[x1 * 4 + c] * ax;
					to[c] = (uint8_t)((t * (256 - ay) + b * ay) >> 16);
				}
			}
		}
	}
}

// One cover downloaded and made ready, for free(). 0 for done, 1 for no usable picture, -1 for a network failure.
static int unity_fetch_art(uint32_t cover_id, UnityArt **art)
{
	*art = NULL;
	char url[80];
	snprintf(url, sizeof url, "/api/boxart/%u", (unsigned)cover_id);
	uint8_t *body = NULL;
	size_t length = 0;
	const int result = http_get("assets.xboxunity.net", url, UNITY_MAX_WRAP, &body, &length);
	if (result != 0)
		return result;
	int w = 0, h = 0;
	unsigned char *const rgba = unity_decode(body, length, &w, &h);
	free(body);
	if (!rgba)
		return 1;
	UnityArt *const made = malloc(sizeof *made);
	if (made) {
		unity_front(rgba, w, h, COVER_ART_W, COVER_ART_H, made->small);
		unity_front(rgba, w, h, COVER_ART_W * 2, COVER_ART_H * 2, made->big);
		*art = made;
	}
	stbi_image_free(rgba);
	return made ? 0 : 1;
}

// Writes a game's XboxUnity cover; unity_lock is held. The old one stays unless the new one is whole.
static bool unity_save(uint32_t title_id, const UnityArt *art)
{
	char path[64], fresh[64];
	cover_path(title_id, "xu", path, sizeof path);
	cover_path(title_id, "xut", fresh, sizeof fresh);
	const int fd = open(fresh, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	if (fd < 0)
		return false;
	bool good = write(fd, unity_magic, UNITY_HEADER) == UNITY_HEADER &&
		write(fd, art->small, UNITY_SMALL_BYTES) == UNITY_SMALL_BYTES && write(fd, art->big, UNITY_BIG_BYTES) == UNITY_BIG_BYTES;
	close(fd);
	if (good) {
		good = false;
		// The old one can't be removed while the decoding thread has it open, which is for a moment.
		for (int tries = 0; tries < 20 && !good; tries++) {
			if (unity_marked(title_id, "xu"))
				(void)unlink(path);
			good = rename(fresh, path) == 0;
			if (!good)
				nanosleep(&(struct timespec){ 0, 50000000L }, NULL);
		}
	}
	if (!good) {
		(void)unlink(fresh);
		xsdk_log_write("covers: can't save %s, errno %d", path, errno);
	}
	return good;
}

// The best cover XboxUnity has for a title, made ready. 0 for done, 1 for none, -1 for a network failure.
static int unity_best(uint32_t title_id, UnityArt **art)
{
	*art = NULL;
	UnityCover *const covers = malloc(UNITY_COVERS * sizeof *covers);
	if (!covers)
		return -1;
	const int count = unity_list(title_id, covers, UNITY_COVERS);
	int result = count < 0 ? -1 : 1;
	// The next best if one is broken.
	for (int i = 0; i < count && i < 3 && result == 1; i++)
		result = unity_fetch_art(covers[i].id, art);
	free(covers);
	return result;
}

// Gets a game its default XboxUnity cover if it should have one and hasn't. -1 for a network failure.
static int unity_default(uint32_t title_id)
{
	if (unity_marked(title_id, "xu") || unity_marked(title_id, "xl") || unity_marked(title_id, "xun") ||
		unity_marked(title_id, "cc"))
		return 0;
	UnityArt *art = NULL;
	const int result = unity_best(title_id, &art);
	if (result < 0)
		return -1;
	(void)pthread_mutex_lock(&unity_lock);
	if (result == 1) {
		unity_mark(title_id, "xun");
	} else if (!unity_marked(title_id, "xu") && !unity_marked(title_id, "xl") && unity_save(title_id, art)) {
		// (Unless the user chose something while it was coming down.)
		unity_mark_changed(title_id);
	}
	(void)pthread_mutex_unlock(&unity_lock);
	free(art);
	return 0;
}

// The default cover fetched again whatever is there, in place of any choice of the user's. As unity_best.
static int unity_refetch(uint32_t title_id)
{
	UnityArt *art = NULL;
	int result = unity_best(title_id, &art);
	if (result != 0)
		return result;
	(void)pthread_mutex_lock(&unity_lock);
	if (unity_save(title_id, art)) {
		unity_unmark(title_id, "xl");
		unity_unmark(title_id, "xum");
		unity_unmark(title_id, "xun");
		unity_unmark(title_id, "cc");
		unity_mark_changed(title_id);
	} else {
		result = 1;
	}
	(void)pthread_mutex_unlock(&unity_lock);
	free(art);
	return result;
}

// The file a game's cover comes from now, into path: 0 the user's picture, 1 XboxUnity's, 2 Xbox Live's (there or not).
static int cover_source(uint32_t title_id, char *path, size_t path_bytes)
{
	cover_path(title_id, "cc", path, path_bytes);
	if (file_exists(path))
		return 0;
	cover_path(title_id, "xu", path, path_bytes);
	if (!unity_marked(title_id, "xl") && file_exists(path))
		return 1;
	cover_path(title_id, "jpg", path, path_bytes);
	return 2;
}
