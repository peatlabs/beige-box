/*
 *  dns_ios.cpp - Beige Box for iPad: looks up names for the old Mac
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

/*
 *  iPadOS has no /etc/resolv.conf that would say where the DNS server is, and that changes with
 *  the network anyway. So this is one: it takes the old Mac's questions, asks the iPad, and puts
 *  the answers into a packet. Slirp sends everything here that the old Mac sends to its DNS server.
 */

#define BEIGEBOX_KEEPS_VARIABLES
#include "sysdeps.h"
#include "host_dns.h"

#include <arpa/inet.h>
#include <dns_sd.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>
#include <atomic>
#include <string>
#include <vector>

static const size_t MOST_BYTES = 512;		// In a DNS packet over UDP
static const int TIMEOUT = 8000;			// Milliseconds
static const int MOST_QUESTIONS = 32;		// At the same time

static std::atomic<int> port(0);			// Where it listens, in network byte order
static std::atomic<int> questions(0);

struct question {
	int fd;
	sockaddr_in from;
	std::vector<uint8_t> packet;
	size_t end;								// Of the question in there
	std::string name;
	uint16_t type;
	std::vector<uint8_t> answers;
	int count;
	bool done, cut, found;
};

static void put16(std::vector<uint8_t> &v, unsigned n)
{
	v.push_back(n >> 8);
	v.push_back(n);
}

// The question as dns_sd.h wants it, with a backslash before special characters
static bool parse(question &q)
{
	const std::vector<uint8_t> &p = q.packet;
	if (p.size() < 17 || (p[2] & 0xf8) != 0 || p[4] != 0 || p[5] != 1)
		return false;						// Not a plain query with one question
	size_t at = 12;
	while (at < p.size() && p[at]) {
		const size_t len = p[at++];
		if (len > 63 || at + len > p.size() || at > 12 + 255)
			return false;
		for (size_t i = 0; i < len; i++) {
			const uint8_t c = p[at + i];
			char s[8];
			if (c <= ' ' || c >= 127)
				snprintf(s, sizeof(s), "\\%03d", c);
			else
				snprintf(s, sizeof(s), c == '.' || c == '\\' ? "\\%c" : "%c", c);
			q.name += s;
		}
		q.name += '.';
		at += len;
	}
	if (q.name.empty() || at + 5 > p.size() || p[at + 3] != 0 || p[at + 4] != 1)
		return false;						// Only the Internet class
	q.type = p[at + 1] << 8 | p[at + 2];
	q.end = at + 5;
	return true;
}

static void DNSSD_API answer(DNSServiceRef, DNSServiceFlags flags, uint32_t, DNSServiceErrorType error,
	const char *, uint16_t type, uint16_t, uint16_t len, const void *data, uint32_t ttl, void *context)
{
	question &q = *(question *)context;
	if (error == kDNSServiceErr_NoError && (flags & kDNSServiceFlagsAdd) && type == q.type) {
		q.found = true;
		if (q.end + q.answers.size() + 12 + len > MOST_BYTES)
			q.cut = true;
		else {
			put16(q.answers, 0xc00c);		// The name is the one in the question
			put16(q.answers, type);
			put16(q.answers, 1);
			put16(q.answers, ttl >> 16);
			put16(q.answers, ttl);
			put16(q.answers, len);
			q.answers.insert(q.answers.end(), (const uint8_t *)data, (const uint8_t *)data + len);
			q.count++;
		}
	}
	if (!(flags & kDNSServiceFlagsMoreComing))
		q.done = q.found || error != kDNSServiceErr_NoError;
}

static void *ask(void *arg)
{
	question *q = (question *)arg;
	enum { OK = 0, SERVER_FAILED = 2, NO_SUCH_NAME = 3 } result = SERVER_FAILED;
	const bool local = q->name.size() >= 6 && strcasecmp(q->name.c_str() + q->name.size() - 6, "local.") == 0;
	DNSServiceRef ref;						// With that flag, it says when there's no such name
	if (local)								// The old Mac doesn't know those, and iPadOS would ask for permission
		result = NO_SUCH_NAME;
	else if (DNSServiceQueryRecord(&ref, kDNSServiceFlagsReturnIntermediates, 0, q->name.c_str(), q->type, kDNSServiceClass_IN, answer, q) == kDNSServiceErr_NoError) {
		pollfd p = {DNSServiceRefSockFD(ref), POLLIN, 0};
		const time_t start = time(NULL);
		while (!q->done && time(NULL) - start < TIMEOUT / 1000 && poll(&p, 1, TIMEOUT) > 0)
			if (DNSServiceProcessResult(ref) != kDNSServiceErr_NoError)
				break;
		DNSServiceRefDeallocate(ref);
		if (q->found)
			result = OK;
		else if (q->done)					// It isn't known whether there's anything else with that name
			result = q->type == kDNSServiceType_A ? NO_SUCH_NAME : OK;
	}
	std::vector<uint8_t> &r = q->packet;
	r.resize(q->end);
	r[2] = 0x80 | (r[2] & 1) | (q->cut ? 2 : 0);	// An answer
	r[3] = 0x80 | result;
	r[6] = q->count >> 8;
	r[7] = q->count;
	r[8] = r[9] = r[10] = r[11] = 0;
	r.insert(r.end(), q->answers.begin(), q->answers.end());
	sendto(q->fd, r.data(), r.size(), 0, (sockaddr *)&q->from, sizeof(q->from));
	close(q->fd);
	delete q;
	questions--;
	return NULL;
}

static int listen_here(void)
{
	const int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0)
		return -1;
	sockaddr_in a = {};
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	socklen_t len = sizeof(a);
	if (bind(fd, (sockaddr *)&a, sizeof(a)) < 0 || getsockname(fd, (sockaddr *)&a, &len) < 0) {
		close(fd);
		return -1;
	}
	port = a.sin_port;
	return fd;
}

static void *serve(void *arg)
{
	int fd = (int)(intptr_t)arg;
	for (;;) {
		uint8_t buffer[MOST_BYTES];
		sockaddr_in from;
		socklen_t len = sizeof(from);
		const ssize_t n = fd < 0 ? -1 : recvfrom(fd, buffer, sizeof(buffer), 0, (sockaddr *)&from, &len);
		if (n < 0) {
			if (fd >= 0 && errno == EINTR)
				continue;
			if (fd >= 0)					// iPadOS takes sockets away while the iPad sleeps
				close(fd);
			sleep(1);
			fd = listen_here();
			continue;
		}
		question *q = new question();
		q->from = from;
		q->packet.assign(buffer, buffer + n);
		pthread_t thread;
		if (questions >= MOST_QUESTIONS || !parse(*q) || (q->fd = dup(fd)) < 0) {
			delete q;						// The old Mac asks again
			continue;
		}
		questions++;
		if (pthread_create(&thread, NULL, ask, q) == 0)
			pthread_detach(thread);
		else {
			questions--;
			close(q->fd);
			delete q;
		}
	}
	return NULL;
}

int host_dns_start(void)
{
	if (port != 0)
		return 0;
	const int fd = listen_here();
	pthread_t thread;
	if (fd < 0)
		return -1;
	if (pthread_create(&thread, NULL, serve, (void *)(intptr_t)fd) != 0) {
		close(fd);
		port = 0;
		return -1;
	}
	pthread_detach(thread);
	return 0;
}

int host_dns_port(void)
{
	return port;
}
