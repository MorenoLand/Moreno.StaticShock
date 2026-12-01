/* zlib inflate after Mark Adler's puff, taken from the HexaEngine client runtime. */
typedef struct {
	const unsigned char *in;
	size_t inlen, incnt;
	long bitbuf;
	int bitcnt;
	unsigned char *out;
	size_t outlen, outcnt;
} InflateState;

typedef struct {
	short count[16];
	short symbol[288];
} InflateTable;

static int inf_bits(InflateState *s, int need) {
	long val = s->bitbuf;
	while (s->bitcnt < need) {
		if (s->incnt == s->inlen) return -1;
		val |= (long)s->in[s->incnt++] << s->bitcnt;
		s->bitcnt += 8;
	}
	s->bitbuf = val >> need;
	s->bitcnt -= need;
	return (int)(val & ((1L << need) - 1));
}

static int inf_decode(InflateState *s, const InflateTable *h) {
	int len, code = 0, first = 0, count, index = 0;
	for (len = 1; len <= 15; len++) {
		int b = inf_bits(s, 1);
		if (b < 0) return -1;
		code |= b;
		count = h->count[len];
		if (code - count < first) return h->symbol[index + (code - first)];
		index += count;
		first += count;
		first <<= 1;
		code <<= 1;
	}
	return -2;
}

static int inf_construct(InflateTable *h, const short *length, int n) {
	int symbol, len, left;
	short offs[16];
	for (len = 0; len <= 15; len++) h->count[len] = 0;
	for (symbol = 0; symbol < n; symbol++) h->count[length[symbol]]++;
	if (h->count[0] == n) return 0;
	left = 1;
	for (len = 1; len <= 15; len++) {
		left <<= 1;
		left -= h->count[len];
		if (left < 0) return left;
	}
	offs[1] = 0;
	for (len = 1; len < 15; len++) offs[len + 1] = (short)(offs[len] + h->count[len]);
	for (symbol = 0; symbol < n; symbol++)
		if (length[symbol] != 0) h->symbol[offs[length[symbol]]++] = (short)symbol;
	return left;
}

static int inf_codes(InflateState *s, const InflateTable *lencode, const InflateTable *distcode) {
	static const short lens[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
	static const short lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
	static const short dists[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
	static const short dext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
	for (;;) {
		int symbol = inf_decode(s, lencode);
		if (symbol < 0) return symbol;
		if (symbol < 256) {
			if (s->outcnt == s->outlen) return -3;
			s->out[s->outcnt++] = (unsigned char)symbol;
		} else if (symbol == 256) {
			return 0;
		} else {
			int len, dist, extra;
			symbol -= 257;
			if (symbol >= 29) return -4;
			if ((extra = inf_bits(s, lext[symbol])) < 0) return -1;
			len = lens[symbol] + extra;
			symbol = inf_decode(s, distcode);
			if (symbol < 0 || symbol >= 30) return -5;
			if ((extra = inf_bits(s, dext[symbol])) < 0) return -1;
			dist = dists[symbol] + extra;
			if ((size_t)dist > s->outcnt || s->outcnt + (size_t)len > s->outlen) return -6;
			while (len--) {
				s->out[s->outcnt] = s->out[s->outcnt - (size_t)dist];
				s->outcnt++;
			}
		}
	}
}

static size_t inflate_produced;
static int inflate_lenient;

/* Inflates a zlib stream into out (outlen bytes); returns 0 on success. */
static int inflate_zlib(const unsigned char *in, size_t inlen, unsigned char *out, size_t outlen) {
	InflateState s;
	int last;
	if (inlen < 2) return -1;
	memset(&s, 0, sizeof s);
	s.in = in + 2;
	s.inlen = inlen - 2;
	s.out = out;
	s.outlen = outlen;
	do {
		int type;
		last = inf_bits(&s, 1);
		type = inf_bits(&s, 2);
		if (last < 0 || type < 0) return -1;
		if (type == 0) {
			unsigned len, nlen;
			s.bitbuf = 0;
			s.bitcnt = 0;
			if (s.incnt + 4 > s.inlen) return -1;
			len = s.in[s.incnt] | (unsigned)s.in[s.incnt + 1] << 8;
			nlen = s.in[s.incnt + 2] | (unsigned)s.in[s.incnt + 3] << 8;
			s.incnt += 4;
			if (len != (~nlen & 0xffff)) return -1;
			if (s.incnt + len > s.inlen || s.outcnt + len > s.outlen) return -1;
			memcpy(s.out + s.outcnt, s.in + s.incnt, len);
			s.incnt += len;
			s.outcnt += len;
		} else if (type == 1 || type == 2) {
			static InflateTable lencode, distcode;
			short lengths[320];
			int err;
			if (type == 1) {
				int symbol = 0;
				for (; symbol < 144; symbol++) lengths[symbol] = 8;
				for (; symbol < 256; symbol++) lengths[symbol] = 9;
				for (; symbol < 280; symbol++) lengths[symbol] = 7;
				for (; symbol < 288; symbol++) lengths[symbol] = 8;
				inf_construct(&lencode, lengths, 288);
				for (symbol = 0; symbol < 30; symbol++) lengths[symbol] = 5;
				inf_construct(&distcode, lengths, 30);
			} else {
				static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
				int nlen = inf_bits(&s, 5) + 257, ndist = inf_bits(&s, 5) + 1, ncode = inf_bits(&s, 4) + 4, index;
				if (nlen > 286 || ndist > 30) return -1;
				for (index = 0; index < ncode; index++) {
					int b = inf_bits(&s, 3);
					if (b < 0) return -1;
					lengths[order[index]] = (short)b;
				}
				for (; index < 19; index++) lengths[order[index]] = 0;
				if (inf_construct(&lencode, lengths, 19) != 0) return -1;
				index = 0;
				while (index < nlen + ndist) {
					int symbol = inf_decode(&s, &lencode);
					if (symbol < 0) return -1;
					if (symbol < 16) {
						lengths[index++] = (short)symbol;
					} else {
						int len = 0, rep;
						if (symbol == 16) {
							if (index == 0) return -1;
							len = lengths[index - 1];
							rep = 3 + inf_bits(&s, 2);
						} else if (symbol == 17) {
							rep = 3 + inf_bits(&s, 3);
						} else {
							rep = 11 + inf_bits(&s, 7);
						}
						if (index + rep > nlen + ndist) return -1;
						while (rep--) lengths[index++] = (short)len;
					}
				}
				err = inf_construct(&lencode, lengths, nlen);
				if (err < 0 || (err > 0 && nlen - lencode.count[0] != 1)) return -1;
				err = inf_construct(&distcode, lengths + nlen, ndist);
				if (err < 0 || (err > 0 && ndist - distcode.count[0] != 1)) return -1;
			}
			err = inf_codes(&s, &lencode, &distcode);
			if (err != 0) return err;
		} else {
			return -1;
		}
	} while (!last);
	inflate_produced = s.outcnt;
	return s.outcnt == outlen || inflate_lenient ? 0 : -1;
}
