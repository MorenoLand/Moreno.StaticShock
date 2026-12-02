/* NetStream for the Flash player: an FLV file from the movie's folder,
   played in time; its video frames (VP6, vp6.c) are decoded in order up to
   the time played and the last one is what a Video object attached to the
   stream shows. Sound is not played. Included by flash.c. */

#include "vp6.c"

typedef struct {
	size_t at, len; /* the frame data within the file */
	long long ms;
	int codec, alpha;
	int cropX, cropY; /* VP6: pixels cut off the right and the bottom */
} FlvFrame;

typedef struct {
	size_t at, len; /* the audio data within the file */
	long long ms;
} FlvAudio;

struct FlStream {
	unsigned char *data;
	size_t size;
	FlvFrame *frames;
	int nframes, next;
	FlvAudio *audio;
	int naudio, nextAudio, audioFmt, audioRate, audioIs16, audioStereo, audioStream;
	long long start, pausedAt;
	int paused;
	Vp6 *dec;
	FlImg *img; /* the frame shown */
	double time;
};

static unsigned be24(const unsigned char *p) { return (unsigned)p[0] << 16 | (unsigned)p[1] << 8 | p[2]; }

static void flv_stream_free(FlStream *s) {
	if (!s) return;
	free(s->data);
	free(s->frames);
	free(s->audio);
	if (s->audioStream) snd_stream_close(s->audioStream);
	vp6_free(s->dec);
	img_free(s->img);
	free(s);
}

static double flv_stream_time(FlStream *s) { return s ? s->time : 0; }

static void flv_close(AvObj *ns) {
	flv_stream_free(ns->stream);
	ns->stream = NULL;
}

/* play(url): the file is read whole and its video tags listed */
static int flv_open(FlPlayer *p, AvObj *ns, const char *url) {
	char path[MAX_PATH * 2];
	FILE *f;
	long n;
	FlStream *s;
	size_t pos;
	flv_close(ns);
	if (!*url || strstr(url, "://")) return 0;
	snprintf(path, sizeof path, "%s%s", p->base, url);
	f = fopen(path, "rb");
	if (!f) f = fopen(url, "rb");
	if (!f) return 0;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	s = (FlStream *)calloc(1, sizeof *s);
	s->data = (unsigned char *)malloc(n > 0 ? (size_t)n : 1);
	s->size = n > 0 && fread(s->data, 1, (size_t)n, f) == (size_t)n ? (size_t)n : 0;
	fclose(f);
	if (s->size < 13 || memcmp(s->data, "FLV", 3)) {
		flv_stream_free(s);
		return 0;
	}
	pos = ((size_t)s->data[5] << 24 | (size_t)s->data[6] << 16 | (size_t)s->data[7] << 8 | s->data[8]) + 4;
	while (pos + 11 <= s->size) {
		int type = s->data[pos];
		size_t len = be24(s->data + pos + 1);
		long long ms = (long long)be24(s->data + pos + 4) | (long long)s->data[pos + 7] << 24;
		size_t body = pos + 11;
		if (body + len > s->size) break;
		if (type == 8 && len > 1) {
			/* audio: the format is in the first byte of every tag */
			int fl = s->data[body];
			FlvAudio au;
			s->audioFmt = fl >> 4;
			s->audioRate = fl >> 2 & 3;
			s->audioIs16 = fl >> 1 & 1;
			s->audioStereo = fl & 1;
			au.ms = ms;
			au.at = body + 1;
			au.len = len - 1;
			s->audio = (FlvAudio *)realloc(s->audio, (size_t)(s->naudio + 1) * sizeof(FlvAudio));
			s->audio[s->naudio++] = au;
		}
		if (type == 9 && len > 1) {
			int codec = s->data[body] & 15;
			FlvFrame fr;
			fr.ms = ms;
			fr.codec = codec;
			fr.alpha = codec == 5;
			fr.cropX = codec == 4 && len > 2 ? s->data[body + 1] >> 4 : 0;
			fr.cropY = codec == 4 && len > 2 ? s->data[body + 1] & 15 : 0;
			/* VP6: a byte of cropping; VP6 with alpha: and the offset of the alpha plane */
			fr.at = body + 1 + (codec == 4 ? 1 : codec == 5 ? 4 : 0);
			fr.len = body + len > fr.at ? body + len - fr.at : 0;
			s->frames = (FlvFrame *)realloc(s->frames, (size_t)(s->nframes + 1) * sizeof(FlvFrame));
			s->frames[s->nframes++] = fr;
		}
		pos = body + len + 4;
	}
	s->dec = vp6_new();
	s->start = p->now;
	ns->stream = s;
	return 1;
}

static void flv_set_paused(FlStream *s, int paused) {
	int want = paused < 0 ? !s->paused : paused;
	if (want == s->paused) return;
	s->paused = want;
	if (want) s->pausedAt = 0;
}

/* the stream moves on with the time; the frames up to it are decoded */
static void flv_tick(FlStream *s, long long now, long long step) {
	long long played;
	if (s->paused) {
		s->start += step;
		return;
	}
	played = now - s->start;
	s->time = played / 1000.0;
	/* the sound that is due goes to the mixer a little ahead of its time */
	while (s->nextAudio < s->naudio && s->audio[s->nextAudio].ms <= played + 200) {
		FlvAudio *au = &s->audio[s->nextAudio++];
		if (!s->audioStream) s->audioStream = snd_stream_open(s->audioFmt, s->audioRate, s->audioIs16, s->audioStereo);
		if (s->audioStream) snd_stream_push(s->audioStream, s->data + au->at, au->len);
	}
	while (s->next < s->nframes && s->frames[s->next].ms <= played) {
		FlvFrame *fr = &s->frames[s->next++];
		if (fr->codec == 4 || fr->codec == 5) {
			FlImg *img = vp6_decode(s->dec, s->data + fr->at, fr->len);
			if (img && (fr->cropX || fr->cropY) && img->w > fr->cropX && img->h > fr->cropY) {
				/* the picture without the padding the encoder added */
				int w = img->w - fr->cropX, h = img->h - fr->cropY;
				for (int y = 0; y < h; y++) memmove(img->px + (size_t)y * w, img->px + (size_t)y * img->w, (size_t)w * 4);
				img->w = w;
				img->h = h;
			}
			if (img) {
				img_free(s->img);
				s->img = img;
			}
		}
	}
}

/* every NetStream of the player */
static void flv_tick_all(FlPlayer *p, long long step) {
	if (!av_nstreams) return;
	for (AvObj *o = p->objs; o; o = o->next)
		if (o->kind == AVK_NETSTREAM && o->stream) flv_tick(o->stream, p->now, step);
}
