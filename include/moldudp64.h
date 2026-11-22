/*
   moldudp64.h
   ----------------
   Lightweight helpers for working with MoldUDP64-framed input used in
   the test data/generator for this project. The real MoldUDP64 protocol
   is a simple framing envelope that prefixes a block of messages with a
   20-byte header. This header contains a session identifier, a sequence
   number and a message count. Each message inside the envelope is then
   stored sequentially.

   This header-only API focuses on deframing that envelope into a list
   of (pointer, length) views into the original buffer so higher-level
   parsers can decode the inner messages without copying memory.
*/

#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "../include/itchparser.h"

/* Header layout constants (all sizes in bytes):
   - MOLDUDP64_HEADER_LEN: total header length (20 bytes)
   - MOLDUDP64_SESSION_OFFSET: offset where the session id begins (0)
   - MOLDUDP64_SESSION_LEN: length of the session id field (10 bytes)
   - MOLDUDP64_SEQNUM_OFFSET: offset where the 8-byte sequence number begins (10)
   - MOLDUDP64_MSGCOUNT_OFFSET: offset where the 2-byte message count begins (18)
*/
static constexpr size_t MOLDUDP64_HEADER_LEN = 20;
static constexpr size_t MOLDUDP64_SESSION_OFFSET = 0;
static constexpr size_t MOLDUDP64_SESSION_LEN = 10;
static constexpr size_t MOLDUDP64_SEQNUM_OFFSET = 10;
static constexpr size_t MOLDUDP64_MSGCOUNT_OFFSET = 18;

/* Special message-count values used by the generator used for tests:
   - 0x0000 indicates heartbeat (no messages)
   - 0xFFFF indicates end-of-session
   The deframer in this codebase intentionally ignores these control
   values because the test data generator never emits them for regular
   message files.
*/
static constexpr uint16_t MOLDUDP64_HEARTBEAT = 0x0000;
static constexpr uint16_t MOLDUDP64_END_OF_SESSION = 0xFFFF;

/* MoldUDPMessage
   A non-owning view into one inner message inside a MoldUDP64 envelope.
   Fields:
   - data: pointer into the original buffer where this message's payload begins
   - length: number of bytes in the message payload

   Note: this struct does NOT own the memory pointed to by data. The caller
   must ensure the original buffer remains valid while any MoldUDPMessage
   views are in use.
*/
struct MoldUDPMessage
{
	const uint8_t* data;
	uint16_t length;
};

/* deframe_moldudp64
   ------------------
   Extracts the sequence of inner messages from a MoldUDP64-framed buffer.
   Parameters:
   - buf: pointer to the start of the incoming byte buffer (raw bytes)
   - buf_len: total number of valid bytes at buf

   Behaviour and guarantees:
   - If buf_len is smaller than MOLDUDP64_HEADER_LEN, the function returns
	 an empty vector because there is not even a complete envelope header.
   - Otherwise the function reads the message count from the header and
	 iterates over the declared message blocks, producing a MoldUDPMessage
	 view for each. It validates that each declared block fits inside
	 buf_len; if any block claims a length that would run past the end of
	 the buffer the function returns an empty vector to signal malformed data.
   - This deframer is intentionally simple: it does not attempt to handle
	 heartbeats (message count 0x0000), end-of-session, or gap recovery.
	 It is designed for file-based synthetic input produced by the project's
	 generator where those cases do not occur.

   Return value:
   - A vector of MoldUDPMessage entries, one per inner message. Each entry
	 points into the original buffer and therefore does not allocate or copy
	 the message payload.
*/
std::vector<MoldUDPMessage> deframe_moldudp64(const uint8_t* buf, size_t buf_len);

/* MoldPacket
   One packet out of a stream of MoldUDP64 packets laid back to back (a
   .mold file from tools/itch_to_mold.py, or test/gen_test.cpp). Each packet
   is self-delimiting -- header message count plus per-message lengths --
   so the stream needs no extra framing.
   - sequence: sequence number of the packet's first message
   - count: header message count (MOLDUDP64_HEARTBEAT or
     MOLDUDP64_END_OF_SESSION for the control packets, which carry none)
   - length: bytes the packet occupies, header included
   - messages: views into the buffer, as from deframe_moldudp64
*/
struct MoldPacket
{
	uint64_t sequence;
	uint16_t count;
	size_t length;
	std::vector<MoldUDPMessage> messages;
};

/* next_moldudp64_packet
   Parses the packet that starts at buf. Returns nullopt when the header or
   any message block runs past buf_len. Heartbeat and end-of-session packets
   are returned (header only, no messages) so the caller decides what they
   mean.
*/
std::optional<MoldPacket> next_moldudp64_packet(const uint8_t* buf, size_t buf_len);

/* MoldSequencer
   The spec's sequence rules (hardware-orderbook spec/moldudp64.yaml), shared
   with the RTL and its testbenches. Call Begin with each packet's header,
   then End once the packet is over.
   - End-of-session is ignored: no gap check, nothing applied.
   - A sequence below the expected one is a retransmission: its messages
     are not applied and the expected sequence does not move. A packet that
     starts below it but runs past it is dropped whole, as the RTL does.
   - A sequence above the expected one is a gap; gap_seen() stays set.
   - End(true) marks a packet that failed its FCS. It was already applied
     (the RTL forwards cut-through and cannot take it back), so a resend
     must not apply twice; but its own header may be the corrupted part.
     So it advances the sequence only if it started at the expected one.
     tainted() stays set from then on: the book may hold its corrupted
     messages. (The RTL advances by the messages it parsed, which is
     count whenever the payload is intact, as it always is here.)
*/
class MoldSequencer
{
public:
	bool Begin(uint64_t sequence, uint16_t count);   // true: apply its messages
	void End(bool bad = false);
	bool gap_seen() const { return gaps_ != 0; }
	bool tainted() const { return tainted_; }
	uint64_t gaps() const { return gaps_; }
	uint64_t retransmissions() const { return retransmissions_; }

private:
	bool have_expected_ = false;
	bool pending_ = false;
	bool tainted_ = false;
	uint64_t expected_ = 0;
	uint64_t sequence_ = 0;
	uint64_t next_ = 0;
	uint64_t gaps_ = 0;
	uint64_t retransmissions_ = 0;
};
