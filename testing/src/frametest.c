// SPDX-License-Identifier: GPL-2.0
/* frametest - raw Ethernet frame generator/verifier for XDP driver tests.
 *
 * Uses ethertype 0x88B5 (IEEE local experimental) so test traffic can be
 * matched exactly by the test BPF programs and by the receive socket,
 * without touching IP.  Every frame carries a header with magic, sequence
 * number, TX timestamp and declared payload length, followed by a
 * seq-derived byte pattern that the receiver verifies byte-for-byte —
 * any stale-cache/DMA-sync corruption shows up as a "corrupt" count.
 *
 * Modes:
 *   tx    - flood frames to a destination MAC (size, count, pps limit)
 *   rx    - receive and verify frames, print stats
 *   echo  - tx + verify the echoed-back frames (against xdp_echo/xsk_echo
 *           on the DUT); reports loss, corruption and round-trip time
 *
 * Frame sizes sweep a range (-s min:max) so short frames (< 60 bytes on
 * the wire) exercise the drivers' padding paths: a runt that the DUT
 * fails to pad/FCS correctly never arrives back (counted as loss).
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <getopt.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define FT_ETHERTYPE	0x88B5
#define FT_MAGIC	0x46544553u	/* "FTES" */
#define MAX_FRAME	9018

struct ft_hdr {
	uint32_t magic;
	uint32_t seq;
	uint64_t tx_ns;
	uint16_t pay_len;	/* pattern bytes after this header */
	uint16_t flags;
} __attribute__((packed));

#define MIN_FRAME ((int)(ETH_HLEN + sizeof(struct ft_hdr)))	/* 34 */

static volatile sig_atomic_t stop;

static void on_sig(int sig)
{
	(void)sig;
	stop = 1;
}

static uint64_t now_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

static int parse_mac(const char *s, uint8_t mac[ETH_ALEN])
{
	return sscanf(s, "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx",
		      &mac[0], &mac[1], &mac[2], &mac[3], &mac[4], &mac[5])
	       == ETH_ALEN ? 0 : -1;
}

static uint8_t pattern_byte(uint32_t seq, uint16_t i)
{
	return (uint8_t)(seq * 7 + i * 13 + 0x5a);
}

struct stats {
	uint64_t sent, rcvd, corrupt, short_rx, matched, unmatched;
	uint64_t rtt_min, rtt_max, rtt_sum;
};

static void fill_frame(uint8_t *buf, int frame_len, uint32_t seq,
		       const uint8_t *dst, const uint8_t *src)
{
	struct ethhdr *eth = (struct ethhdr *)buf;
	struct ft_hdr *h = (struct ft_hdr *)(buf + ETH_HLEN);
	uint16_t pay = frame_len - MIN_FRAME;
	uint8_t *p = buf + MIN_FRAME;
	uint16_t i;

	memcpy(eth->h_dest, dst, ETH_ALEN);
	memcpy(eth->h_source, src, ETH_ALEN);
	eth->h_proto = htons(FT_ETHERTYPE);
	h->magic = htonl(FT_MAGIC);
	h->seq = htonl(seq);
	h->tx_ns = now_ns();	/* host order; only read back locally */
	h->pay_len = htons(pay);
	h->flags = 0;
	for (i = 0; i < pay; i++)
		p[i] = pattern_byte(seq, i);
}

/* Returns 0 ok, -1 not-a-test-frame/short, 1 corrupt.  seq/tx_ns out. */
static int check_frame(const uint8_t *buf, int len, uint32_t *seq,
		       uint64_t *tx_ns)
{
	const struct ft_hdr *h = (const struct ft_hdr *)(buf + ETH_HLEN);
	const uint8_t *p = buf + MIN_FRAME;
	uint16_t pay, i;

	if (len < MIN_FRAME)
		return -1;
	if (ntohl(h->magic) != FT_MAGIC)
		return 1;	/* header trashed */
	*seq = ntohl(h->seq);
	*tx_ns = h->tx_ns;
	pay = ntohs(h->pay_len);
	/* Padding may legitimately extend short frames on the wire; only
	 * the declared payload must be intact and must fit. */
	if (MIN_FRAME + pay > len)
		return 1;
	for (i = 0; i < pay; i++)
		if (p[i] != pattern_byte(*seq, i))
			return 1;
	return 0;
}

static int open_sock(const char *ifname, int *ifindex, uint8_t src[ETH_ALEN])
{
	struct sockaddr_ll sll = { 0 };
	struct ifreq ifr = { 0 };
	int fd;

	fd = socket(AF_PACKET, SOCK_RAW, htons(FT_ETHERTYPE));
	if (fd < 0) {
		perror("socket(AF_PACKET) - run as root");
		exit(1);
	}
	snprintf(ifr.ifr_name, IFNAMSIZ, "%s", ifname);
	if (ioctl(fd, SIOCGIFINDEX, &ifr) < 0) {
		perror("SIOCGIFINDEX");
		exit(1);
	}
	*ifindex = ifr.ifr_ifindex;
	if (ioctl(fd, SIOCGIFHWADDR, &ifr) < 0) {
		perror("SIOCGIFHWADDR");
		exit(1);
	}
	memcpy(src, ifr.ifr_hwaddr.sa_data, ETH_ALEN);

	sll.sll_family = AF_PACKET;
	sll.sll_protocol = htons(FT_ETHERTYPE);
	sll.sll_ifindex = *ifindex;
	if (bind(fd, (struct sockaddr *)&sll, sizeof(sll)) < 0) {
		perror("bind");
		exit(1);
	}
	return fd;
}

/* Receive one frame, skipping our own outgoing copies.  Returns length
 * or 0 on timeout. */
static int recv_frame(int fd, uint8_t *buf, int timeout_ms)
{
	struct sockaddr_ll from;
	socklen_t fl = sizeof(from);
	struct pollfd pfd = { .fd = fd, .events = POLLIN };
	int n;

	for (;;) {
		n = poll(&pfd, 1, timeout_ms);
		if (n <= 0)
			return 0;
		fl = sizeof(from);
		n = recvfrom(fd, buf, MAX_FRAME, 0,
			     (struct sockaddr *)&from, &fl);
		if (n < 0) {
			if (errno == EINTR)
				return 0;
			perror("recvfrom");
			exit(1);
		}
		if (from.sll_pkttype == PACKET_OUTGOING)
			continue;
		return n;
	}
}

static void print_stats(const char *tag, const struct stats *st, double secs)
{
	fprintf(stderr,
		"%s: sent=%llu rcvd=%llu corrupt=%llu unmatched=%llu short=%llu",
		tag,
		(unsigned long long)st->sent, (unsigned long long)st->rcvd,
		(unsigned long long)st->corrupt,
		(unsigned long long)st->unmatched,
		(unsigned long long)st->short_rx);
	if (st->sent)
		fprintf(stderr, " lost=%lld",
			(long long)(st->sent - st->matched));
	if (st->matched)
		fprintf(stderr, " rtt_us[min/avg/max]=%.1f/%.1f/%.1f",
			st->rtt_min / 1e3,
			st->rtt_sum / (double)st->matched / 1e3,
			st->rtt_max / 1e3);
	if (secs > 0.0)
		fprintf(stderr, " (%.0f pps)", st->sent / secs);
	fprintf(stderr, "\n");
}

static void drain_echoes(int fd, struct stats *st, int timeout_ms)
{
	uint8_t buf[MAX_FRAME];
	uint32_t seq;
	uint64_t tx_ns;
	int n;

	while ((n = recv_frame(fd, buf, timeout_ms)) > 0) {
		st->rcvd++;
		switch (check_frame(buf, n, &seq, &tx_ns)) {
		case 0: {
			uint64_t rtt = now_ns() - tx_ns;

			st->matched++;
			if (rtt < st->rtt_min)
				st->rtt_min = rtt;
			if (rtt > st->rtt_max)
				st->rtt_max = rtt;
			st->rtt_sum += rtt;
			break;
		}
		case 1:
			st->corrupt++;
			break;
		default:
			st->short_rx++;
			break;
		}
		timeout_ms = 0;	/* just drain what is queued */
	}
}

static void usage(void)
{
	fprintf(stderr,
"usage: frametest tx|rx|echo -i IFACE [options]\n"
"  tx/echo: -d DSTMAC        destination MAC (required)\n"
"           -s MIN[:MAX]     frame size sweep incl. headers (default 60:1514,\n"
"                            min %d; below 60 exercises runt padding)\n"
"           -n COUNT         number of frames (default: until -t or Ctrl-C)\n"
"           -p PPS           rate limit (default 1000)\n"
"  all:     -t SECONDS       stop after SECONDS\n"
"exit code: 0 = clean, 1 = corruption seen, 2 = loss seen (echo mode)\n"
"           or usage error, 3 = rx mode received no test frames\n",
		MIN_FRAME);
	exit(2);
}

int main(int argc, char **argv)
{
	const char *mode, *ifname = NULL;
	uint8_t dst[ETH_ALEN] = { 0 }, src[ETH_ALEN];
	int have_dst = 0, size_min = 60, size_max = 1514;
	long long count = -1;
	int pps = 1000, secs = 0;
	int fd, ifindex, opt;
	struct stats st = { .rtt_min = UINT64_MAX };
	uint64_t t0, t_end = 0, next_tx;
	uint32_t seq = 0;
	int frame_len, is_echo, ret = 0;
	uint8_t buf[MAX_FRAME];

	if (argc < 2)
		usage();
	mode = argv[1];
	optind = 2;
	while ((opt = getopt(argc, argv, "i:d:s:n:p:t:h")) != -1) {
		switch (opt) {
		case 'i': ifname = optarg; break;
		case 'd':
			if (parse_mac(optarg, dst)) {
				fprintf(stderr, "bad MAC: %s\n", optarg);
				return 2;
			}
			have_dst = 1;
			break;
		case 's': {
			int n = sscanf(optarg, "%d:%d", &size_min, &size_max);

			if (n < 1) {
				fprintf(stderr, "bad size range: %s\n", optarg);
				return 2;
			}
			if (n == 1)
				size_max = size_min;
			break;
		}
		case 'n': count = atoll(optarg); break;
		case 'p': pps = atoi(optarg); break;
		case 't': secs = atoi(optarg); break;
		default: usage();
		}
	}
	if (!ifname)
		usage();
	if (size_min < MIN_FRAME || size_max > MAX_FRAME ||
	    size_min > size_max) {
		fprintf(stderr, "size range must be %d..%d\n", MIN_FRAME,
			MAX_FRAME);
		return 2;
	}

	signal(SIGINT, on_sig);
	signal(SIGTERM, on_sig);
	fd = open_sock(ifname, &ifindex, src);

	is_echo = !strcmp(mode, "echo");
	t0 = now_ns();
	if (secs)
		t_end = t0 + (uint64_t)secs * 1000000000ull;

	if (!strcmp(mode, "rx")) {
		uint64_t last = t0;

		while (!stop && (!t_end || now_ns() < t_end)) {
			uint32_t rseq;
			uint64_t tx_ns;
			int n = recv_frame(fd, buf, 500);

			if (n > 0) {
				st.rcvd++;
				switch (check_frame(buf, n, &rseq, &tx_ns)) {
				case 0: st.matched++; break;
				case 1: st.corrupt++; break;
				default: st.short_rx++; break;
				}
			}
			if (now_ns() - last > 2000000000ull) {
				print_stats("rx", &st, 0);
				last = now_ns();
			}
		}
		print_stats("rx final", &st, 0);
		if (st.corrupt)
			return 1;
		if (!st.rcvd) {
			fprintf(stderr,
				"rx: FAIL - no test frames received at all\n");
			return 3;
		}
		return 0;
	}

	if (strcmp(mode, "tx") && !is_echo)
		usage();
	if (!have_dst)
		usage();

	frame_len = size_min;
	next_tx = now_ns();
	while (!stop && (count < 0 || (long long)st.sent < count) &&
	       (!t_end || now_ns() < t_end)) {
		uint64_t t = now_ns();

		if (t < next_tx) {
			if (is_echo)
				drain_echoes(fd, &st, 0);
			continue;
		}
		next_tx += 1000000000ull / (pps > 0 ? pps : 1000);

		fill_frame(buf, frame_len, seq, dst, src);
		if (send(fd, buf, frame_len, 0) < 0) {
			if (errno == ENOBUFS || errno == EAGAIN ||
			    errno == EINTR)
				continue;
			perror("send");
			break;
		}
		st.sent++;
		seq++;
		if (++frame_len > size_max)
			frame_len = size_min;

		if (is_echo && (st.sent & 0x3f) == 0)
			drain_echoes(fd, &st, 0);
		if ((st.sent % 10000) == 0)
			print_stats(mode, &st, (now_ns() - t0) / 1e9);
	}

	if (is_echo) {
		/* allow stragglers to come home */
		drain_echoes(fd, &st, 500);
		drain_echoes(fd, &st, 500);
	}
	print_stats("final", &st, (now_ns() - t0) / 1e9);

	if (st.corrupt)
		ret = 1;
	else if (is_echo && st.matched < st.sent)
		ret = 2;
	return ret;
}
