#ifdef FSX_POSIX
#define _DEFAULT_SOURCE
#endif

#include "tweb.h"

#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#ifdef MSG_NOSIGNAL
#define SEND_FLAGS MSG_NOSIGNAL
#else
#define SEND_FLAGS 0
#endif

enum { HEAD_MAX = 4096, WAITING = 6 };

static const char PAGE[] =
	"<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>Send to Xbox</title>"
	"<style>body{background:#181d26;color:#f2f4f7;font:16px system-ui,sans-serif;max-width:520px;margin:auto;padding:16px}"
	"h1{font-weight:300}input,button{width:100%;box-sizing:border-box;font:inherit;padding:12px;margin:0 0 10px;background:#232b37;"
	"color:#f2f4f7;border:1px solid #3d4756}button{background:#7ac143;color:#071002;border:0;font-weight:600}"
	"#msg{color:#ffb454;min-height:22px}.d{background:#232b37;padding:10px;margin-bottom:6px;overflow-wrap:anywhere}"
	".s{color:#a9b2be;font-size:13px}.b{height:6px;background:#3d4756;margin-top:6px}.b i{display:block;height:100%;background:#7ac143}</style>"
	"<h1>Send to Xbox</h1><input id=pin inputmode=numeric maxlength=4 placeholder='PIN shown on the TV'>"
	"<input id=file type=file accept=.torrent><input id=magnet placeholder='or paste a magnet link'><button id=send>Send</button>"
	"<div id=msg></div><div id=list></div><script>"
	"const $=i=>document.getElementById(i);try{$('pin').value=localStorage.pin||''}catch(e){}"
	"if(location.hash.length==5)$('pin').value=location.hash.slice(1);"
	"const call=(u,o={})=>fetch(u,Object.assign(o,{headers:{'X-Pin':$('pin').value}}));"
	"$('send').onclick=async()=>{const f=$('file').files[0],m=$('magnet').value.trim();if(!f&&!m){$('msg').textContent='Choose a file or paste a link.';return}"
	"try{localStorage.pin=$('pin').value}catch(e){}$('msg').textContent='Sending...';"
	"try{const r=await call(f?'/torrent':'/magnet',{method:'POST',body:f||m});$('msg').textContent=await r.text();"
	"if(r.ok){$('file').value='';$('magnet').value=''}}catch(e){$('msg').textContent='The Xbox did not answer.'}};"
	"async function tick(){if($('pin').value.length==4){try{const r=await call('/list');if(r.ok){const l=await r.json();$('list').textContent='';"
	"for(const d of l){const e=document.createElement('div');e.className='d';e.textContent=d.name;const s=document.createElement('div');s.className='s';"
	"s.textContent=d.percent+'% - '+d.state;const b=document.createElement('div');b.className='b';const i=document.createElement('i');i.style.width=d.percent+'%';"
	"b.append(i);e.append(s,b);$('list').append(e)}}}catch(e){}}setTimeout(tick,3000)}tick();</script>";

static pthread_t thread;
static volatile bool running, stopping;
static int listener = -1;
static char the_pin[8];
static int wrong;
static time_t shut_until;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static TwebItem waiting[WAITING];
static int waiting_count;

static void send_all(int s, const char *data, size_t n)
{
	while (n) {
		const ssize_t put = send(s, data, n, SEND_FLAGS);
		if (put <= 0)
			return;
		data += put;
		n -= (size_t)put;
	}
}

static void answer(int s, const char *status, const char *type, const char *body)
{
	char head[256];
	const int n = snprintf(head, sizeof head,
		"HTTP/1.1 %s\r\nContent-Type: %s; charset=utf-8\r\nContent-Length: %u\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
		status, type, (unsigned)strlen(body));
	send_all(s, head, (size_t)n);
	send_all(s, body, strlen(body));
}

// A header's value in the request's head, "" if it isn't there.
static void header_value(const char *head, const char *name, char *out, size_t out_bytes)
{
	out[0] = 0;
	const size_t n = strlen(name);
	for (const char *line = strstr(head, "\r\n"); line; line = strstr(line + 2, "\r\n")) {
		if (!strncasecmp(line + 2, name, n) && line[2 + n] == ':') {
			const char *v = line + 3 + n;
			while (*v == ' ')
				v++;
			snprintf(out, out_bytes, "%.*s", (int)strcspn(v, "\r\n"), v);
			return;
		}
	}
}

static void list_json(int s)
{
	static TorrentInfo info[TORRENT_MAX];
	static char out[TORRENT_MAX * 400 + 8];
	static const char *const states[] = { "checking", "getting details", "waiting", "downloading", "paused", "seeding", "finished", "failed",
		"choose the files on the TV" };
	const int n = torrent_snapshot(info, TORRENT_MAX);
	size_t at = (size_t)snprintf(out, sizeof out, "[");
	for (int i = 0; i < n; i++) {
		char name[TORRENT_NAME * 2 + 1];
		size_t w = 0;
		for (const unsigned char *p = (const unsigned char *)info[i].name; *p && w + 2 < sizeof name; p++) {
			if (*p < 0x20)
				continue;
			if (*p == '"' || *p == '\\')
				name[w++] = '\\';
			name[w++] = (char)*p;
		}
		name[w] = 0;
		at += (size_t)snprintf(out + at, sizeof out - at, "%s{\"name\":\"%s\",\"percent\":%d,\"state\":\"%s\"}", i ? "," : "", name,
			info[i].size ? (int)(info[i].done * 100 / info[i].size) : 0, states[info[i].state]);
	}
	snprintf(out + at, sizeof out - at, "]");
	answer(s, "200 OK", "application/json", out);
}

static void serve(int s)
{
	static char head[HEAD_MAX + 1];
	size_t got = 0;
	char *end = NULL;
	const time_t began = time(NULL);
	while (got < HEAD_MAX && !end) {
		const ssize_t n = recv(s, head + got, HEAD_MAX - got, 0);
		if (n <= 0 || stopping || time(NULL) - began > 8)
			return;
		got += (size_t)n;
		head[got] = 0;
		end = strstr(head, "\r\n\r\n");
	}
	if (!end)
		return;
	const bool get = !strncmp(head, "GET ", 4), post = !strncmp(head, "POST ", 5);
	const char *const path = head + (post ? 5 : 4);
	if (get && !strncmp(path, "/ ", 2)) {
		answer(s, "200 OK", "text/html", PAGE);
		return;
	}
	const bool list = get && !strncmp(path, "/list ", 6);
	const bool file = post && !strncmp(path, "/torrent ", 9);
	const bool link = post && !strncmp(path, "/magnet ", 8);
	if (!list && !file && !link) {
		answer(s, "404 Not Found", "text/plain", "Nothing here.");
		return;
	}
	char value[32];
	header_value(head, "X-Pin", value, sizeof value);
	if (time(NULL) < shut_until) {
		answer(s, "429 Too Many Requests", "text/plain", "Too many wrong PINs. Wait a minute.");
		return;
	}
	if (strcmp(value, the_pin)) {
		if (value[0] && ++wrong >= 5) {
			wrong = 0;
			shut_until = time(NULL) + 60;
		}
		answer(s, "403 Forbidden", "text/plain", "Wrong PIN.");
		return;
	}
	wrong = 0;
	if (list) {
		list_json(s);
		return;
	}
	header_value(head, "Content-Length", value, sizeof value);
	const unsigned long length = strtoul(value, NULL, 10);
	if (!length || length > (link ? (unsigned long)TORRENT_MAGNET_MAX - 1 : (unsigned long)TORRENT_FILE_MAX)) {
		answer(s, "413 Content Too Large", "text/plain",
			link ? "That link is too long, or empty." : "That file is over 16 MB, or empty.");
		return;
	}
	uint8_t *const body = calloc(length + 1, 1);
	if (!body) {
		answer(s, "500 Internal Server Error", "text/plain", "The Xbox is out of memory.");
		return;
	}
	const size_t head_bytes = (size_t)(end + 4 - head);
	size_t have = got - head_bytes < length ? got - head_bytes : length;
	memcpy(body, head + head_bytes, have);
	while (have < length) {
		const ssize_t n = recv(s, body + have, length - have, 0);
		if (n <= 0 || stopping || time(NULL) - began > 30) {
			free(body);
			return;
		}
		have += (size_t)n;
	}
	TwebItem item = { link, body, length, { { 0 }, "", 0, 0, false } };
	char message[96] = "";
	const bool good = link ? torrent_look_magnet((const char *)body, &item.look, message, sizeof message)
						   : torrent_look(body, length, &item.look, message, sizeof message);
	if (!good) {
		free(body);
		answer(s, "400 Bad Request", "text/plain", message);
		return;
	}
	pthread_mutex_lock(&lock);
	const bool room = waiting_count < WAITING;
	if (room)
		waiting[waiting_count++] = item;
	pthread_mutex_unlock(&lock);
	if (!room) {
		free(body);
		answer(s, "503 Service Unavailable", "text/plain", "Answer the ones already sent first, on the TV.");
		return;
	}
	answer(s, "200 OK", "text/plain", "Sent. Look at the TV.");
}

// Reads what is still coming and drops it. A request turned down before its body was read has to be taken all the same:
// closing on unread data resets the connection, and the browser never sees why.
static void swallow(int s)
{
	static char bin[4096];
	const time_t began = time(NULL);
	size_t total = 0;
	while (!stopping && total < 64u * 1024 * 1024 && time(NULL) - began <= 30) {
		const ssize_t n = recv(s, bin, sizeof bin, 0);
		if (n <= 0)
			return;
		total += (size_t)n;
	}
}

static void *server(void *argument)
{
	(void)argument;
	while (!stopping) {
		struct pollfd fd = { listener, POLLIN, 0 };
		if (poll(&fd, 1, 250) <= 0)
			continue;
		const int s = accept(listener, NULL, NULL);
		if (s < 0)
			continue;
		(void)fcntl(s, F_SETFL, 0);
		const struct timeval timeout = { .tv_sec = 4, .tv_usec = 0 };
		(void)setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
		(void)setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
		serve(s);
		(void)shutdown(s, SHUT_WR);
		swallow(s);
		close(s);
	}
	return NULL;
}

bool tweb_start(int port, const char *pin)
{
	if (running)
		return true;
	snprintf(the_pin, sizeof the_pin, "%s", pin);
	listener = socket(AF_INET, SOCK_STREAM, 0);
	if (listener < 0)
		return false;
	const int one = 1;
	(void)setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	struct sockaddr_in at;
	memset(&at, 0, sizeof at);
	at.sin_family = AF_INET;
	at.sin_port = htons((uint16_t)port);
	stopping = false;
	if (bind(listener, (struct sockaddr *)&at, sizeof at) != 0 || listen(listener, 4) != 0 ||
		pthread_create(&thread, NULL, server, NULL) != 0) {
		close(listener);
		listener = -1;
		return false;
	}
	running = true;
	return true;
}

void tweb_stop(void)
{
	if (!running)
		return;
	stopping = true;
	pthread_join(thread, NULL);
	close(listener);
	listener = -1;
	running = false;
}

bool tweb_running(void)
{
	return running;
}

bool tweb_take(TwebItem *item)
{
	pthread_mutex_lock(&lock);
	const bool any = waiting_count > 0;
	if (any) {
		*item = waiting[0];
		memmove(waiting, waiting + 1, (size_t)(--waiting_count) * sizeof waiting[0]);
	}
	pthread_mutex_unlock(&lock);
	return any;
}
