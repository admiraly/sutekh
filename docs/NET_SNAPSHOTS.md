# Late join over Sutekh::net

Reserve `snapshot_capacity` bytes in each participating `SuNetSessionDesc`. Zero
disables snapshots. The buffer is shared by send and receive, so each session runs
one transfer at a time. The network calls run on the thread that owns the session
and the receiving host world. The transport uses complete nonblocking datagrams.

1. Capture a canonical SUHSNAP with `su_host_snapshot_write` at a committed
   tick boundary. The baseline is `su_host_tick(world)`, which is also the first
   INPUT tick the late joiner will replay.
2. Coordinate the authoritative sender, baseline, and a nonzero, increasing
   transfer ticket through the lobby. Bind the replacement peer's new route on
   each surviving peer with `su_net_peer_rejoin`. For a reconnect, retire the old
   transport connection before rebinding its slot so delayed INPUT and BYE
   datagrams from it are discarded. Use a fresh endpoint or relay connection
   handle for the replacement.
3. Call `su_net_snapshot_expect` on the joining peer before it polls post-baseline
   INPUT. It prepares host restore, current-tick input, and tick scratch during
   setup. Keep the joining simulation paused until apply succeeds. The world
   must remain alive throughout the transfer.
4. Once the peers have completed the ordinary schema, content, and tick-rate
   handshake, call `su_net_snapshot_send` on the authority. It copies the image
   into its session buffer and hashes the copied bytes. Keep polling both sides
   and sending per-peer INPUT, including a frame for a tick with no writes.
   Keep the gap within the 256-tick input rings. If the game is moving faster
   than the joiner can receive its baseline, pause input production or capture a
   newer baseline and retry with a fresh ticket.
5. Once `su_net_snapshot_status` reports READY, call `su_net_snapshot_apply` at the
   simulation boundary. The application uses the transactional in-place variant
   of `su_host_snapshot_restore`. This validates the complete state against the
   receiving world's identity before committing it. Successful apply clears old
   queued host inputs and exposes retained network inputs. The sender reports
   COMPLETE when it receives confirmation that apply committed.
6. For each tick, wait for the needed per-peer inputs using
   `su_net_peek_remote_input`. Check that encoded records carry that tick, queue
   them for the current tick with `su_host_input_push_encoded` in the game's
   deterministic peer order, and call `su_host_step` for one tick. Consume the
   frames after the step commits. Use `su_host_input_clear` to discard pending
   writes before retrying a failed catch-up tick. Keep the execution tier and
   schedule fixed while using the prepared host storage. A game may also send
   all authoritative catch-up writes from one peer, as the integration test does.

Canceling, timing out, or disconnecting before apply leaves the receiving world
at its old committed state. Start a new transfer using a new ticket. A lost
terminal ACK can leave the sender reporting a timeout even after the receiver
committed. The lobby can reconcile that case using the receiver's baseline and
current digest. The timeout counts polls without progress. Set
`snapshot_timeout_polls` according to the game's poll cadence.

## Wire framing

Two additive SUNET1 message types use explicit little-endian encoding over the
existing 24-byte session header. Snapshot opt-in requires matching configured
source addresses. Virtual transports populate `from.peer_tag` with the bound
connection's tag. Existing message types retain their formats.

| Type | Fields after the common header |
| --- | --- |
| 6, chunk | u64 ticket, u64 baseline, u32 full size, u32 zero-based chunk index, u32 chunk count, u32 zero, SHA-256[32], up to 1024 payload bytes |
| 7, acknowledgement | u64 ticket, u32 first missing chunk, u32 selective receipt mask, u32 state, u32 result |

The receiver stores only chunks within its 16-chunk window. The ACK's mask is
relative to the first missing index. The sender retries missing chunks at its
configured retransmit interval. After receipt of the entire image, the receiver
checks SHA-256 and the embedded SUHSNAP baseline before making it available to
apply. Duplicates still elicit ACKs. The sender probes until it sees the final
apply result. A FAILED acknowledgement can also terminate a transfer in either
direction.

## NAT or relay transport

The [relay adapter example](../examples/net_relay_adapter.h) maps stable
`SuNetAddr.peer_tag` values to authenticated datagram connection handles. The
integration test drives that adapter through a fault-injected datagram provider.
The provider owns matchmaking, identity, NAT negotiation, and relay fallback.
An application can implement the two provider callbacks with an ICE/TURN
datagram channel or a peer-to-peer SDK configured for unreliable messages. Use
the provider's authenticated receive handle for routing and use the lobby to
rotate handles on reconnect. Unknown and retired handles are dropped, even if a
datagram names a valid SUNET1 peer index.

Keep provider message queues bounded, preserve datagram boundaries, propagate
would-block and oversize results, and fill the receive handle on every datagram.
For channels with a small MTU, choose smaller INPUT redundancy or use a provider
that supports the full `SU_NET_MAX_PACKET_BYTES` message size. Snapshot datagrams
top out at 1112 bytes before any provider encapsulation. SHA-256 verifies snapshot
integrity. Use a provider with peer authentication and encryption for internet
sessions.
