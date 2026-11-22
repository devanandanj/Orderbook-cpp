/*
 * test_moldudp64.cpp
 *
 * Unit tests for deframe_moldudp64.
 * 
 */

#include <cassert>
#include <cstdio>
#include <cstring>

#include "../include/moldudp64.h"

static void test_deframe_two_messages() {
    /* Header (20 bytes) + two message blocks:
       Block 1: length=3, data={0xAA, 0xBB, 0xCC}
       Block 2: length=2, data={0x11, 0x22}
       Total buffer size = 20 + (2+3) + (2+2) = 29 bytes */

    uint8_t buf[29] = { 0 };

    /* Session (offset 0-9) — left as 0, deframe_moldudp64 doesn't need it
       Sequence Number (offset 10-17) — left as 0, not used */

    /* Message Count = 2 at offset 18 (2 bytes, big-endian) */
    buf[18] = 0x00; buf[19] = 0x02;

    /* Message Block 1, starts at offset 20 */
    buf[20] = 0x00; buf[21] = 0x03;               /* length = 3 */
    buf[22] = 0xAA; buf[23] = 0xBB; buf[24] = 0xCC; /* data */

    /* Message Block 2, starts at offset 25 */
    buf[25] = 0x00; buf[26] = 0x02;               /* length = 2 */
    buf[27] = 0x11; buf[28] = 0x22;                /* data */

    auto messages = deframe_moldudp64(buf, sizeof(buf));

    assert(messages.size() == 2);

    assert(messages[0].length == 3);
    assert(messages[0].data[0] == 0xAA);
    assert(messages[0].data[1] == 0xBB);
    assert(messages[0].data[2] == 0xCC);

    assert(messages[1].length == 2);
    assert(messages[1].data[0] == 0x11);
    assert(messages[1].data[1] == 0x22);

    printf("deframe_moldudp64 (two messages): PASS\n");
    printf("  messages.size()=%zu\n", messages.size());
}

static void test_deframe_zero_extra_messages() {
    /* Header only, Message Count = 0 messages worth of payload but
       Message Count field itself set to a normal small value: 1 message, empty data.
       (Message Data "can be zero length" per spec — worth covering.) */

    uint8_t buf[22] = { 0 };

    /* Message Count = 1 at offset 18 */
    buf[18] = 0x00; buf[19] = 0x01;

    /* Message Block 1, starts at offset 20 — length = 0, no data bytes follow */
    buf[20] = 0x00; buf[21] = 0x00;

    auto messages = deframe_moldudp64(buf, sizeof(buf));

    assert(messages.size() == 1);
    assert(messages[0].length == 0);

    printf("deframe_moldudp64 (zero-length message): PASS\n");
}

static void test_deframe_heartbeat_rejected() {
    /* Message Count = 0x0000 (Heartbeat) — out of scope, must return empty. */
    uint8_t buf[MOLDUDP64_HEADER_LEN] = { 0 };
    buf[18] = 0x00; buf[19] = 0x00;

    auto messages = deframe_moldudp64(buf, sizeof(buf));

    assert(messages.empty());
    printf("deframe_moldudp64 (heartbeat rejected): PASS\n");
}

static void test_deframe_end_of_session_rejected() {
    /* Message Count = 0xFFFF (End of Session) — out of scope, must return empty. */
    uint8_t buf[MOLDUDP64_HEADER_LEN] = { 0 };
    buf[18] = 0xFF; buf[19] = 0xFF;

    auto messages = deframe_moldudp64(buf, sizeof(buf));

    assert(messages.empty());
    printf("deframe_moldudp64 (end-of-session rejected): PASS\n");
}

static void test_deframe_truncated_header() {
    /* Buffer shorter than the 20-byte header itself. */
    uint8_t buf[10] = { 0 };

    auto messages = deframe_moldudp64(buf, sizeof(buf));

    assert(messages.empty());
    printf("deframe_moldudp64 (truncated header): PASS\n");
}

static void test_deframe_truncated_message_block() {
    /* Header claims Message Count = 1, but buffer is cut off
       partway through that message's declared length. */
    uint8_t buf[23] = { 0 };

    buf[18] = 0x00; buf[19] = 0x01;   /* Message Count = 1 */

    /* Message Block 1, starts at offset 20 — claims length = 10,
       but buffer ends at offset 22 (only 2 bytes of data actually present). */
    buf[20] = 0x00; buf[21] = 0x0A;   /* length = 10 (declared, but not enough room) */

    auto messages = deframe_moldudp64(buf, sizeof(buf));

    assert(messages.empty());
    printf("deframe_moldudp64 (truncated message block): PASS\n");
}

static void test_packet_stream() {
    /* Three packets back to back:
       [0]  seq 5, two messages (lengths 3, 1)   -> 20 + 5 + 3 = 28 bytes
       [28] heartbeat, seq 7                      -> 20 bytes
       [48] seq 7, one message (length 2)         -> 20 + 4 = 24 bytes
       [72] end of session                        -> 20 bytes            */
    uint8_t buf[92] = { 0 };
    buf[17] = 5;  buf[19] = 2;
    buf[21] = 3;  buf[22] = 'A'; buf[23] = 'B'; buf[24] = 'C';
    buf[26] = 1;  buf[27] = 'D';
    buf[28 + 17] = 7;                                   /* heartbeat: count 0 */
    buf[48 + 17] = 7; buf[48 + 19] = 1;
    buf[48 + 21] = 2; buf[48 + 22] = 'E'; buf[48 + 23] = 'F';
    buf[72 + 18] = 0xFF; buf[72 + 19] = 0xFF;           /* end of session */

    size_t off = 0;
    auto p = next_moldudp64_packet(buf + off, sizeof(buf) - off);
    assert(p && p->sequence == 5 && p->count == 2 && p->length == 28);
    assert(p->messages.size() == 2 && p->messages[1].length == 1 && p->messages[1].data[0] == 'D');

    off += p->length;
    p = next_moldudp64_packet(buf + off, sizeof(buf) - off);
    assert(p && p->count == MOLDUDP64_HEARTBEAT && p->length == MOLDUDP64_HEADER_LEN && p->messages.empty());

    off += p->length;
    p = next_moldudp64_packet(buf + off, sizeof(buf) - off);
    assert(p && p->sequence == 7 && p->length == 24 && p->messages[0].data[1] == 'F');

    off += p->length;
    p = next_moldudp64_packet(buf + off, sizeof(buf) - off);
    assert(p && p->count == MOLDUDP64_END_OF_SESSION && off + p->length == sizeof(buf));

    /* A packet cut short in its last message block is rejected. */
    assert(!next_moldudp64_packet(buf, 27).has_value());
    assert(!next_moldudp64_packet(buf, 19).has_value());
    printf("next_moldudp64_packet (stream): PASS\n");
}

static void test_sequencer() {
    MoldSequencer s;
    assert(s.Begin(100, 3) && !s.gap_seen());          /* first packet: any sequence */
    s.End();
    assert(s.Begin(103, MOLDUDP64_HEARTBEAT));         /* heartbeat carries the next sequence */
    s.End();
    assert(!s.Begin(101, 2));                          /* retransmission: not applied */
    s.End();
    assert(!s.Begin(102, 4));                          /* overlaps the expected one: dropped whole */
    s.End();
    assert(s.Begin(103, 2) && !s.gap_seen());          /* expected did not move */
    s.End();
    assert(!s.Begin(104, MOLDUDP64_HEARTBEAT));        /* stale heartbeat */
    s.End();
    assert(s.retransmissions() == 3 && s.gaps() == 0 && !s.tainted());
    assert(s.Begin(108, 1) && s.gaps() == 1);          /* 105..107 lost */
    s.End();
    assert(s.Begin(109, 2) && !s.tainted());           /* failed its FCS */
    s.End(true);
    assert(!s.Begin(109, 2) && s.tainted());           /* its resend is a retransmission */
    s.End();
    assert(!s.Begin(110, 1));                          /* a bad stale packet taints nothing more */
    s.End(true);
    assert(!s.Begin(500, MOLDUDP64_END_OF_SESSION));   /* ignored, no gap check */
    s.End();
    assert(s.Begin(111, 1) && s.gaps() == 1 && s.gap_seen());
    s.End();
    assert(s.Begin(900, 1) && s.gaps() == 2);          /* bad, seq possibly corrupted */
    s.End(true);
    assert(s.Begin(112, 1) && s.gaps() == 2);          /* expected did not jump to 901 */
    s.End();

    MoldSequencer first;
    assert(first.Begin(50, 2));                        /* bad first packet: nothing to trust */
    first.End(true);
    assert(first.Begin(50, 2) && first.tainted() && first.gaps() == 0);
    first.End();
    printf("MoldSequencer: PASS\n");
}

int main() {
    test_deframe_two_messages();
    test_deframe_zero_extra_messages();
    test_deframe_heartbeat_rejected();
    test_deframe_end_of_session_rejected();
    test_deframe_truncated_header();
    test_deframe_truncated_message_block();
    test_packet_stream();
    test_sequencer();

    printf("\nAll moldudp64 tests PASSED\n");
    return 0;
}
