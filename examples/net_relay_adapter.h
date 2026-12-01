/* Optional SuNetTransport example for a datagram relay or peer-to-peer SDK. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SUTEKH_EXAMPLE_NET_RELAY_ADAPTER_H
#define SUTEKH_EXAMPLE_NET_RELAY_ADAPTER_H

#include <string.h>

#include "sutekh/net.h"

/* The provider admits authenticated connections before polling. It sends one unreliable datagram
 * at a time and reports its authenticated connection handle on receive. Zero is an unused route. */
typedef uint32_t (*SuExampleRelaySend)(void *, uint64_t connection, const void *, size_t);
typedef uint32_t (*SuExampleRelayRecv)(void *, uint64_t *connection, void *, size_t, size_t *);

typedef struct SuExampleRelayRoute {
    uint64_t connection;
    uint32_t peer_tag;
    uint32_t reserved;
} SuExampleRelayRoute;

typedef struct SuExampleRelay {
    SuExampleRelaySend send;
    SuExampleRelayRecv recv;
    void *user;
    SuExampleRelayRoute routes[SU_NET_MAX_PEERS];
} SuExampleRelay;

static inline uint32_t su_example_relay_send(void *user, const SuNetAddr *to, const void *bytes, size_t len) {
    SuExampleRelay *relay = user;
    uint32_t i;
    for (i = 0u; i < SU_NET_MAX_PEERS; i++) {
        const SuExampleRelayRoute *r = &relay->routes[i];
        if (r->connection != 0u && r->peer_tag == to->peer_tag) {
            return relay->send(relay->user, r->connection, bytes, len);
        }
    }
    return SU_E_IO;
}

static inline uint32_t su_example_relay_recv(void *user, SuNetAddr *from, void *bytes, size_t cap, size_t *len) {
    SuExampleRelay *relay = user;
    uint64_t connection = 0u;
    uint32_t st = relay->recv(relay->user, &connection, bytes, cap, len);
    uint32_t i;
    if (st != SU_OK || *len == 0u) {
        return st;
    }
    for (i = 0u; i < SU_NET_MAX_PEERS; i++) {
        const SuExampleRelayRoute *r = &relay->routes[i];
        if (r->connection != 0u && r->connection == connection) {
            if (from != NULL) {
                memset(from, 0, sizeof *from);
                from->peer_tag = r->peer_tag;
            }
            return SU_OK;
        }
    }
    *len = 0u;
    return SU_E_RESOURCE_LIMIT; /* consumed and dropped; poll can continue with the next datagram */
}

static inline SuNetTransport su_example_relay_transport(SuExampleRelay *relay) {
    SuNetTransport transport = {su_example_relay_send, su_example_relay_recv, relay};
    return transport;
}

#endif
