/* sound.c - sound for the Flash player: SWF/FLV sound decoding and a waveOut mixer.
   #included by flash.c after windows.h. Everything is static and prefixed snd_/Snd.

   Output is 44100 Hz stereo signed 16-bit through waveOut (winmm.dll loaded at run time).
   A mixer thread fills a small ring of buffers from the active voices (clips) and streams.
   All public calls take snd_cs; the mixer takes it while it mixes one buffer. */

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <mmsystem.h>

#define SND_RATE 44100
#define SND_BUFS 4          /* buffers in the ring */
#define SND_BUF_FRAMES 661  /* ~15 ms each, ~60 ms total */
#define SND_MAX_VOICES 64
#define SND_MAX_STREAMS 16
#define SND_MP3_PENDING_MAX (512 * 1024)

/* MP3: minimp3 (CC0, https://github.com/lieff/minimp3) */
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_SIMD
#include "minimp3.h"

/* ---------------------------------------------------------------- decoded sound */

typedef struct SndClip SndClip;
struct SndClip {
	short *pcm;      /* interleaved stereo at SND_RATE */
	size_t frames;
};

/* Source PCM as a decoder produces it, before resampling. */
typedef struct {
	short *s;        /* interleaved, ch channels */
	size_t frames;
	int ch;
	double rate;
} SndPcm;

static double snd_rate_hz(int rate)
{
	switch (rate & 3) {
	case 0: return 5512.5;
	case 1: return 11025.0;
	case 2: return 22050.0;
	default: return 44100.0;
	}
}

/* ---------------------------------------------------------------- PCM */

static int snd_decode_pcm(int is16, int ch, const unsigned char *d, size_t len, SndPcm *out)
{
	size_t bps = is16 ? 2 : 1, n = len / (bps * (size_t)ch), i, total = n * (size_t)ch;
	if (!n) return 0;
	out->s = (short *)malloc(total * sizeof(short));
	if (!out->s) return 0;
	for (i = 0; i < total; i++) {
		if (is16) out->s[i] = (short)(unsigned short)(d[i * 2] | (d[i * 2 + 1] << 8));
		else out->s[i] = (short)(((int)d[i] - 128) * 256);
	}
	out->frames = n;
	out->ch = ch;
	return 1;
}

/* ---------------------------------------------------------------- Flash ADPCM */

static const int snd_ima_step[89] = {
	7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
	50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
	253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
	1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
	3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442,
	11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
	32767
};
static const int snd_adpcm_idx2[2] = { -1, 2 };
static const int snd_adpcm_idx3[4] = { -1, -1, 2, 4 };
static const int snd_adpcm_idx4[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
static const int snd_adpcm_idx5[16] = { -1, -1, -1, -1, -1, -1, -1, -1, 1, 2, 4, 6, 8, 10, 13, 16 };

typedef struct {
	const unsigned char *d;
	size_t bits, pos; /* total bits, bit position */
} SndBits;

static unsigned snd_bits(SndBits *b, int n)
{
	unsigned v = 0;
	while (n-- > 0) {
		v = (v << 1) | ((b->d[b->pos >> 3] >> (7 - (b->pos & 7))) & 1);
		b->pos++;
	}
	return v;
}

/* One code of `nb` bits: updates the predictor and step index. */
static void snd_adpcm_step(int code, int nb, const int *idxtab, int *pred, int *index)
{
	int step = snd_ima_step[*index], sign = 1 << (nb - 1), mag = code & (sign - 1);
	int diff = step >> (nb - 1), mask = sign >> 1, k = 0;
	for (; mask; mask >>= 1, k++)
		if (mag & mask) diff += step >> k;
	if (code & sign) *pred -= diff; else *pred += diff;
	if (*pred > 32767) *pred = 32767;
	if (*pred < -32768) *pred = -32768;
	*index += idxtab[mag];
	if (*index < 0) *index = 0;
	if (*index > 88) *index = 88;
}

static int snd_decode_adpcm(int ch, const unsigned char *d, size_t len, SndPcm *out)
{
	SndBits b;
	int nb, c, pred[2], index[2];
	const int *idxtab;
	size_t cap, n = 0;
	short *s;
	if (len < 1) return 0;
	b.d = d; b.bits = len * 8; b.pos = 0;
	nb = (int)snd_bits(&b, 2) + 2;
	idxtab = nb == 2 ? snd_adpcm_idx2 : nb == 3 ? snd_adpcm_idx3 : nb == 4 ? snd_adpcm_idx4 : snd_adpcm_idx5;
	cap = (b.bits / (size_t)(nb * ch)) + 2;
	s = (short *)malloc(cap * (size_t)ch * sizeof(short));
	if (!s) return 0;
	/* a packet header is 22 bits per channel */
	while (b.bits - b.pos >= (size_t)(22 * ch)) {
		int i;
		for (c = 0; c < ch; c++) {
			pred[c] = (short)snd_bits(&b, 16);
			index[c] = (int)snd_bits(&b, 6);
			if (index[c] > 88) index[c] = 88;
			s[n * ch + c] = (short)pred[c];
		}
		n++;
		for (i = 1; i < 4096 && b.bits - b.pos >= (size_t)(nb * ch); i++) {
			for (c = 0; c < ch; c++) {
				snd_adpcm_step((int)snd_bits(&b, nb), nb, idxtab, &pred[c], &index[c]);
				s[n * ch + c] = (short)pred[c];
			}
			n++;
		}
		if (i < 4096) break; /* last, short packet */
	}
	if (!n) { free(s); return 0; }
	out->s = s;
	out->frames = n;
	out->ch = ch;
	return 1;
}

/* ---------------------------------------------------------------- MP3 (plug point) */

/* Decodes whole MP3 frames from d[0..len). Sets *used to the bytes consumed (whole frames only, plus any
   junk skipped while looking for a frame sync, e.g. SWF's SeekSamples / SampleCount headers) and fills out
   (out->rate from the frame headers). Returns 1 when out holds samples. Both clips (whole data) and streams
   (bytes kept pending between pushes) come here. No decoder yet. */
static mp3dec_t snd_mp3_stream_dec; /* the layer 3 state a stream keeps from one block to the next */
static int snd_mp3_stream_ready;

static int snd_decode_mp3(const unsigned char *d, size_t len, size_t *used, SndPcm *out, int stream)
{
	mp3dec_t local, *dec = &local;
	mp3dec_frame_info_t info;
	short pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
	short *all = NULL;
	size_t off = 0, n = 0, cap = 0;
	int ch = 0, hz = 0;
	if (stream) {
		if (!snd_mp3_stream_ready) mp3dec_init(&snd_mp3_stream_dec), snd_mp3_stream_ready = 1;
		dec = &snd_mp3_stream_dec;
	} else mp3dec_init(dec);
	*used = 0;
	while (off < len) {
		int got = mp3dec_decode_frame(dec, d + off, (int)(len - off), pcm, &info);
		if (!info.frame_bytes) break; /* not a whole frame yet */
		off += (size_t)info.frame_bytes;
		if (got > 0 && info.channels > 0) {
			size_t add = (size_t)got * (size_t)info.channels;
			if (n + add > cap) {
				short *g;
				cap = (n + add) * 2;
				g = (short *)realloc(all, cap * sizeof(short));
				if (!g) {
					free(all);
					return 0;
				}
				all = g;
			}
			memcpy(all + n, pcm, add * sizeof(short));
			n += add;
			ch = info.channels;
			hz = info.hz;
		}
	}
	*used = off;
	if (!n || !ch) {
		free(all);
		return 0;
	}
	out->s = all;
	out->ch = ch;
	out->frames = n / (size_t)ch;
	out->rate = (double)hz;
	return 1;
}

/* ---------------------------------------------------------------- dispatch */

/* Decodes one self-contained piece of non-MP3 sound to source PCM. */
static int snd_decode_src(int format, int rate, int is16, int stereo, const unsigned char *d, size_t len, SndPcm *out)
{
	int ch = stereo ? 2 : 1;
	memset(out, 0, sizeof(*out));
	out->rate = snd_rate_hz(rate);
	if (!d || !len) return 0;
	switch (format) {
	case 0: case 3: return snd_decode_pcm(is16, ch, d, len, out);
	case 1: return snd_decode_adpcm(ch, d, len, out);
	case 2: {
		size_t used;
		return snd_decode_mp3(d, len, &used, out, 0);
	}
	default: return 0; /* Nellymoser 4/5/6, Speex 11 */
	}
}

static short snd_lerp(short a, short b, double f)
{
	return (short)(a + (b - a) * f);
}

/* ---------------------------------------------------------------- clips */

static SndClip *snd_decode(int format, int rate, int is16, int stereo, const unsigned char *data, size_t len, unsigned samples)
{
	SndPcm p;
	SndClip *c;
	size_t n, m, i;
	double step;
	if (!snd_decode_src(format, rate, is16, stereo, data, len, &p)) return NULL;
	n = p.frames;
	if (samples && samples < n) n = samples;
	if (!n || p.rate <= 0) { free(p.s); return NULL; }
	step = p.rate / SND_RATE;
	m = (size_t)((double)n * SND_RATE / p.rate + 0.5);
	if (!m) m = 1;
	c = (SndClip *)malloc(sizeof(SndClip));
	if (c) c->pcm = (short *)malloc(m * 2 * sizeof(short));
	if (!c || !c->pcm) { free(c); free(p.s); return NULL; }
	c->frames = m;
	for (i = 0; i < m; i++) {
		double pos = (double)i * step, f;
		size_t i0 = (size_t)pos, i1;
		if (i0 >= n) i0 = n - 1;
		i1 = i0 + 1 < n ? i0 + 1 : i0;
		f = pos - (double)i0;
		if (p.ch == 2) {
			c->pcm[i * 2] = snd_lerp(p.s[i0 * 2], p.s[i1 * 2], f);
			c->pcm[i * 2 + 1] = snd_lerp(p.s[i0 * 2 + 1], p.s[i1 * 2 + 1], f);
		} else {
			c->pcm[i * 2] = c->pcm[i * 2 + 1] = snd_lerp(p.s[i0], p.s[i1], f);
		}
	}
	free(p.s);
	return c;
}

static double snd_length(SndClip *c)
{
	return c ? (double)c->frames / SND_RATE : 0.0;
}

/* ---------------------------------------------------------------- mixer state */

typedef struct {
	int id;            /* 0 = free */
	SndClip *clip;
	size_t pos, start;
	int loops;         /* plays left after this one */
	int gl, gr;        /* gains, 0..65536 */
} SndVoice;

typedef struct {
	int id;            /* 0 = free */
	int format, rate, is16, stereo;
	short *q;          /* decoded stereo at SND_RATE */
	size_t qlen, qrd, qcap;
	double rpos;       /* resampler position in source frames, relative to the next chunk */
	short pl, pr;      /* last source frame */
	int have;
	unsigned char *mp3;    /* undecoded MP3 bytes */
	size_t mp3len, mp3cap;
} SndStream;

static CRITICAL_SECTION snd_cs;
static int snd_cs_ready;
static int snd_dev_open, snd_dev_failed;
static volatile LONG snd_quit;
static HANDLE snd_thread, snd_event;
static HMODULE snd_winmm;
static HWAVEOUT snd_wo;
static WAVEHDR snd_hdr[SND_BUFS];
static short snd_buf[SND_BUFS][SND_BUF_FRAMES * 2];
static volatile LONG snd_cycles; /* buffers handed to the device (diagnostic) */
static SndVoice snd_voices[SND_MAX_VOICES];
static SndStream snd_streams[SND_MAX_STREAMS];
static int snd_next_voice = 1, snd_next_stream = 1;

typedef MMRESULT (WINAPI *SndWaveOutOpen)(LPHWAVEOUT, UINT, LPCWAVEFORMATEX, DWORD_PTR, DWORD_PTR, DWORD);
typedef MMRESULT (WINAPI *SndWaveOutHdr)(HWAVEOUT, LPWAVEHDR, UINT);
typedef MMRESULT (WINAPI *SndWaveOutH)(HWAVEOUT);
static SndWaveOutOpen snd_woOpen;
static SndWaveOutHdr snd_woPrepare, snd_woUnprepare, snd_woWrite;
static SndWaveOutH snd_woReset, snd_woClose;

static void snd_lock(void) { if (snd_cs_ready) EnterCriticalSection(&snd_cs); }
static void snd_unlock(void) { if (snd_cs_ready) LeaveCriticalSection(&snd_cs); }

static void snd_mix(short *out, int frames)
{
	static int acc[SND_BUF_FRAMES * 2];
	int i, k, n = frames * 2;
	memset(acc, 0, sizeof(int) * (size_t)n);
	for (k = 0; k < SND_MAX_VOICES; k++) {
		SndVoice *v = &snd_voices[k];
		if (!v->id) continue;
		if (!v->clip || !v->clip->pcm) { v->id = 0; continue; }
		for (i = 0; i < frames; i++) {
			const short *s;
			if (v->pos >= v->clip->frames) {
				if (v->loops > 0 && v->start < v->clip->frames) { v->loops--; v->pos = v->start; }
				else { v->id = 0; v->clip = NULL; break; }
			}
			s = v->clip->pcm + v->pos * 2;
			acc[i * 2] += (s[0] * v->gl) >> 16;
			acc[i * 2 + 1] += (s[1] * v->gr) >> 16;
			v->pos++;
		}
	}
	for (k = 0; k < SND_MAX_STREAMS; k++) {
		SndStream *st = &snd_streams[k];
		size_t avail;
		if (!st->id) continue;
		avail = st->qlen - st->qrd;
		for (i = 0; i < frames && (size_t)i < avail; i++) {
			acc[i * 2] += st->q[(st->qrd + i) * 2];
			acc[i * 2 + 1] += st->q[(st->qrd + i) * 2 + 1];
		}
		st->qrd += (size_t)i;
	}
	for (i = 0; i < n; i++) {
		int a = acc[i];
		out[i] = (short)(a > 32767 ? 32767 : a < -32768 ? -32768 : a);
	}
}

static DWORD WINAPI snd_thread_main(LPVOID arg)
{
	int next = 0;
	(void)arg;
	while (!snd_quit) {
		WaitForSingleObject(snd_event, 50);
		while (!snd_quit && (snd_hdr[next].dwFlags & WHDR_DONE)) {
			snd_lock();
			snd_mix(snd_buf[next], SND_BUF_FRAMES);
			snd_unlock();
			snd_hdr[next].dwFlags &= ~(DWORD)WHDR_DONE;
			snd_woWrite(snd_wo, &snd_hdr[next], sizeof(WAVEHDR));
			InterlockedIncrement(&snd_cycles);
			next = (next + 1) % SND_BUFS;
		}
	}
	return 0;
}

/* Opens the device and starts the mixer thread on first use. Returns 1 when audio is running. */
static int snd_device(void)
{
	WAVEFORMATEX wf;
	int i;
	if (!snd_cs_ready) { InitializeCriticalSection(&snd_cs); snd_cs_ready = 1; }
	if (snd_dev_open) return 1;
	if (snd_dev_failed) return 0;
#ifdef SND_NULL
	snd_dev_failed = 1;
	return 0;
#endif
	if (!snd_winmm) snd_winmm = LoadLibraryA("winmm.dll");
	if (!snd_winmm) { snd_dev_failed = 1; return 0; }
	snd_woOpen = (SndWaveOutOpen)(void (*)(void))GetProcAddress(snd_winmm, "waveOutOpen");
	snd_woPrepare = (SndWaveOutHdr)(void (*)(void))GetProcAddress(snd_winmm, "waveOutPrepareHeader");
	snd_woUnprepare = (SndWaveOutHdr)(void (*)(void))GetProcAddress(snd_winmm, "waveOutUnprepareHeader");
	snd_woWrite = (SndWaveOutHdr)(void (*)(void))GetProcAddress(snd_winmm, "waveOutWrite");
	snd_woReset = (SndWaveOutH)(void (*)(void))GetProcAddress(snd_winmm, "waveOutReset");
	snd_woClose = (SndWaveOutH)(void (*)(void))GetProcAddress(snd_winmm, "waveOutClose");
	if (!snd_woOpen || !snd_woPrepare || !snd_woUnprepare || !snd_woWrite || !snd_woReset || !snd_woClose) {
		snd_dev_failed = 1;
		return 0;
	}
	snd_event = CreateEventA(NULL, FALSE, FALSE, NULL);
	if (!snd_event) { snd_dev_failed = 1; return 0; }
	memset(&wf, 0, sizeof(wf));
	wf.wFormatTag = WAVE_FORMAT_PCM;
	wf.nChannels = 2;
	wf.nSamplesPerSec = SND_RATE;
	wf.wBitsPerSample = 16;
	wf.nBlockAlign = 4;
	wf.nAvgBytesPerSec = SND_RATE * 4;
	if (snd_woOpen(&snd_wo, WAVE_MAPPER, &wf, (DWORD_PTR)snd_event, 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
		CloseHandle(snd_event); snd_event = NULL;
		snd_dev_failed = 1;
		return 0;
	}
	for (i = 0; i < SND_BUFS; i++) {
		memset(&snd_hdr[i], 0, sizeof(WAVEHDR));
		memset(snd_buf[i], 0, sizeof(snd_buf[i]));
		snd_hdr[i].lpData = (LPSTR)snd_buf[i];
		snd_hdr[i].dwBufferLength = sizeof(snd_buf[i]);
		snd_woPrepare(snd_wo, &snd_hdr[i], sizeof(WAVEHDR));
		snd_hdr[i].dwFlags |= WHDR_DONE; /* free for the mixer */
	}
	snd_quit = 0;
	snd_thread = CreateThread(NULL, 0, snd_thread_main, NULL, 0, NULL);
	if (!snd_thread) {
		snd_woReset(snd_wo);
		for (i = 0; i < SND_BUFS; i++) snd_woUnprepare(snd_wo, &snd_hdr[i], sizeof(WAVEHDR));
		snd_woClose(snd_wo);
		CloseHandle(snd_event); snd_event = NULL;
		snd_dev_failed = 1;
		return 0;
	}
	SetThreadPriority(snd_thread, THREAD_PRIORITY_HIGHEST);
	SetEvent(snd_event);
	snd_dev_open = 1;
	return 1;
}

/* ---------------------------------------------------------------- voices */

static void snd_gains(SndVoice *v, double volume, double pan)
{
	double l, r;
	if (volume < 0) volume = 0;
	if (volume > 1) volume = 1;
	if (pan < -1) pan = -1;
	if (pan > 1) pan = 1;
	l = volume * (pan > 0 ? 1 - pan : 1);
	r = volume * (pan < 0 ? 1 + pan : 1);
	v->gl = (int)(l * 65536 + 0.5);
	v->gr = (int)(r * 65536 + 0.5);
}

static SndVoice *snd_find_voice(int id)
{
	int k;
	if (id <= 0) return NULL;
	for (k = 0; k < SND_MAX_VOICES; k++)
		if (snd_voices[k].id == id) return &snd_voices[k];
	return NULL;
}

static int snd_play(SndClip *c, double offset, int loops, double volume, double pan)
{
	SndVoice *v = NULL;
	int k, id;
	size_t start;
	if (!c || !c->pcm || !snd_device()) return 0;
	if (offset < 0) offset = 0;
	start = (size_t)(offset * SND_RATE);
	if (start > c->frames) start = c->frames;
	snd_lock();
	for (k = 0; k < SND_MAX_VOICES; k++)
		if (!snd_voices[k].id) { v = &snd_voices[k]; break; }
	if (!v) { /* steal the oldest */
		v = &snd_voices[0];
		for (k = 1; k < SND_MAX_VOICES; k++)
			if (snd_voices[k].id < v->id) v = &snd_voices[k];
	}
	id = snd_next_voice++;
	if (snd_next_voice <= 0) snd_next_voice = 1;
	v->clip = c;
	v->pos = v->start = start;
	v->loops = loops > 1 ? loops - 1 : 0;
	snd_gains(v, volume, pan);
	v->id = id;
	snd_unlock();
	return id;
}

static void snd_stop(int voice)
{
	SndVoice *v;
	snd_lock();
	if ((v = snd_find_voice(voice)) != NULL) { v->id = 0; v->clip = NULL; }
	snd_unlock();
}

static int snd_playing(int voice)
{
	int r;
	snd_lock();
	r = snd_find_voice(voice) != NULL;
	snd_unlock();
	return r;
}

static double snd_position(int voice)
{
	SndVoice *v;
	double r;
	snd_lock();
	r = (v = snd_find_voice(voice)) != NULL ? (double)v->pos * 1000 / SND_RATE : 0;
	snd_unlock();
	return r;
}

static void snd_set_volume(int voice, double volume, double pan)
{
	SndVoice *v;
	snd_lock();
	if ((v = snd_find_voice(voice)) != NULL) snd_gains(v, volume, pan);
	snd_unlock();
}

static void snd_stop_clip(SndClip *c)
{
	int k;
	if (!c) return;
	snd_lock();
	for (k = 0; k < SND_MAX_VOICES; k++)
		if (snd_voices[k].clip == c) { snd_voices[k].id = 0; snd_voices[k].clip = NULL; }
	snd_unlock();
}

static void snd_free(SndClip *c)
{
	if (!c) return;
	snd_stop_clip(c); /* defensive: the mixer must never see a freed clip */
	free(c->pcm);
	free(c);
}

static void snd_stop_all(void)
{
	int k;
	snd_lock();
	for (k = 0; k < SND_MAX_VOICES; k++) { snd_voices[k].id = 0; snd_voices[k].clip = NULL; }
	snd_unlock();
}

/* ---------------------------------------------------------------- streams */

static SndStream *snd_find_stream(int id)
{
	int k;
	if (id <= 0) return NULL;
	for (k = 0; k < SND_MAX_STREAMS; k++)
		if (snd_streams[k].id == id) return &snd_streams[k];
	return NULL;
}

static void snd_stream_release(SndStream *st)
{
	free(st->q);
	free(st->mp3);
	memset(st, 0, sizeof(*st));
}

static int snd_stream_open(int format, int rate, int is16, int stereo)
{
	SndStream *st = NULL;
	int k, id;
	snd_device(); /* a stream without a device still accepts data */
	snd_lock();
	for (k = 0; k < SND_MAX_STREAMS; k++)
		if (!snd_streams[k].id) { st = &snd_streams[k]; break; }
	if (!st) { /* replace the oldest */
		st = &snd_streams[0];
		for (k = 1; k < SND_MAX_STREAMS; k++)
			if (snd_streams[k].id < st->id) st = &snd_streams[k];
		snd_stream_release(st);
	}
	id = snd_next_stream++;
	if (snd_next_stream <= 0) snd_next_stream = 1;
	memset(st, 0, sizeof(*st));
	st->format = format;
	st->rate = rate;
	st->is16 = is16;
	st->stereo = stereo;
	st->id = id;
	snd_unlock();
	return id;
}

/* Resamples source PCM onto the end of the stream queue, continuing across pushes. Called locked. */
static void snd_stream_append(SndStream *st, const SndPcm *p)
{
	double step = p->rate / SND_RATE, pos = st->have ? st->rpos : 0;
	long n = (long)p->frames;
	size_t need;
	if (n <= 0 || p->rate <= 0) return;
	if (st->qrd > 0 && st->qrd >= st->qlen / 2) { /* compact */
		memmove(st->q, st->q + st->qrd * 2, (st->qlen - st->qrd) * 2 * sizeof(short));
		st->qlen -= st->qrd;
		st->qrd = 0;
	}
	need = st->qlen + (size_t)((double)(n + 1) / step) + 4;
	if (need > st->qcap) {
		size_t cap = st->qcap ? st->qcap : 4096;
		short *q;
		while (cap < need) cap *= 2;
		q = (short *)realloc(st->q, cap * 2 * sizeof(short));
		if (!q) return;
		st->q = q;
		st->qcap = cap;
	}
	while (pos < (double)(n - 1)) {
		long i0 = (long)floor(pos);
		double f = pos - (double)i0;
		short al, ar, bl, br;
		if (i0 < 0) { al = st->pl; ar = st->pr; }
		else if (p->ch == 2) { al = p->s[i0 * 2]; ar = p->s[i0 * 2 + 1]; }
		else al = ar = p->s[i0];
		if (p->ch == 2) { bl = p->s[(i0 + 1) * 2]; br = p->s[(i0 + 1) * 2 + 1]; }
		else bl = br = p->s[i0 + 1];
		if (st->qlen >= st->qcap) break;
		st->q[st->qlen * 2] = snd_lerp(al, bl, f);
		st->q[st->qlen * 2 + 1] = snd_lerp(ar, br, f);
		st->qlen++;
		pos += step;
	}
	st->rpos = pos - (double)n;
	if (p->ch == 2) { st->pl = p->s[(n - 1) * 2]; st->pr = p->s[(n - 1) * 2 + 1]; }
	else st->pl = st->pr = p->s[n - 1];
	st->have = 1;
}

static void snd_stream_push(int id, const unsigned char *data, size_t len)
{
	SndStream *st;
	SndPcm p;
	int fmt, rate, is16, stereo;
	if (!data || !len) return;
	snd_lock();
	st = snd_find_stream(id);
	if (!st) { snd_unlock(); return; }
	fmt = st->format; rate = st->rate; is16 = st->is16; stereo = st->stereo;
	if (fmt == 2) {
		size_t used = 0;
		if (st->mp3len + len > st->mp3cap) {
			size_t cap = st->mp3cap ? st->mp3cap : 16384;
			unsigned char *b;
			while (cap < st->mp3len + len) cap *= 2;
			b = (unsigned char *)realloc(st->mp3, cap);
			if (!b) { snd_unlock(); return; }
			st->mp3 = b;
			st->mp3cap = cap;
		}
		memcpy(st->mp3 + st->mp3len, data, len);
		st->mp3len += len;
		memset(&p, 0, sizeof(p));
		if (snd_decode_mp3(st->mp3, st->mp3len, &used, &p, 1)) {
			snd_stream_append(st, &p);
			free(p.s);
		}
		if (used > st->mp3len) used = st->mp3len;
		if (!used && st->mp3len > SND_MP3_PENDING_MAX) used = st->mp3len - SND_MP3_PENDING_MAX / 2; /* nothing decodes: bound it */
		if (used) {
			memmove(st->mp3, st->mp3 + used, st->mp3len - used);
			st->mp3len -= used;
		}
		snd_unlock();
		return;
	}
	snd_unlock();
	/* decode unlocked; the stream's format fields never change while it is open */
	if (!snd_decode_src(fmt, rate, is16, stereo, data, len, &p)) return;
	snd_lock();
	st = snd_find_stream(id);
	if (st) snd_stream_append(st, &p);
	snd_unlock();
	free(p.s);
}

static double snd_stream_buffered(int id)
{
	SndStream *st;
	double r = 0;
	snd_lock();
	if ((st = snd_find_stream(id)) != NULL) r = (double)(st->qlen - st->qrd) / SND_RATE;
	snd_unlock();
	return r;
}

static void snd_stream_close(int id)
{
	SndStream *st;
	snd_lock();
	if ((st = snd_find_stream(id)) != NULL) snd_stream_release(st);
	snd_unlock();
}

/* ---------------------------------------------------------------- shutdown */

static void snd_shutdown(void)
{
	int k;
	if (snd_dev_open) {
		snd_quit = 1;
		SetEvent(snd_event);
		WaitForSingleObject(snd_thread, INFINITE);
		CloseHandle(snd_thread);
		snd_thread = NULL;
		snd_woReset(snd_wo);
		for (k = 0; k < SND_BUFS; k++) snd_woUnprepare(snd_wo, &snd_hdr[k], sizeof(WAVEHDR));
		snd_woClose(snd_wo);
		snd_wo = NULL;
		CloseHandle(snd_event);
		snd_event = NULL;
		snd_dev_open = 0;
	}
	snd_lock();
	for (k = 0; k < SND_MAX_VOICES; k++) { snd_voices[k].id = 0; snd_voices[k].clip = NULL; }
	for (k = 0; k < SND_MAX_STREAMS; k++) snd_stream_release(&snd_streams[k]);
	snd_unlock();
	snd_dev_failed = 0;
}
