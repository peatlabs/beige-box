/*
 *  host_dns.h - Beige Box for iPad: looks up names for the old Mac (see dns_ios.cpp)
 */

#ifndef HOST_DNS_H
#define HOST_DNS_H

#ifdef __cplusplus
extern "C" {
#endif

int host_dns_start(void);		// Less than 0: error
int host_dns_port(void);		// Of 127.0.0.1, in network byte order

#ifdef __cplusplus
}
#endif

#endif
