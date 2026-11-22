/*
   moldudp64.cpp
   ----------------
   Implementation of deframe_moldudp64 declared in include/moldudp64.h.
   This file performs a simple, bounds-checked pass over a MoldUDP64
   envelope and returns non-owning views into the inner messages.
*/

#include "../include/moldudp64.h"

std::vector<MoldUDPMessage> deframe_moldudp64(const uint8_t* buf, const size_t buf_len) {
	std::vector<MoldUDPMessage> messages;

	if (buf_len < MOLDUDP64_HEADER_LEN)
	{
		return messages;
	}

	const uint16_t message_count = read_u16_be(buf, MOLDUDP64_MSGCOUNT_OFFSET);

	if (message_count == MOLDUDP64_HEARTBEAT || message_count == MOLDUDP64_END_OF_SESSION)
	{
		return messages;
	}

	size_t cursor = MOLDUDP64_HEADER_LEN;

	for (uint16_t i = 0; i < message_count; i++)
	{
		if (cursor + 2 > buf_len) 
		{
			return {};
		}

		const uint16_t msg_len = read_u16_be(buf, cursor);
		cursor += 2;

		if (cursor + msg_len > buf_len)
		{
			return {};
		}

		messages.push_back(MoldUDPMessage{ buf + cursor, msg_len });
		cursor += msg_len;
	}

	return messages;

}

std::optional<MoldPacket> next_moldudp64_packet(const uint8_t* buf, const size_t buf_len) {
	if (buf_len < MOLDUDP64_HEADER_LEN)
	{
		return std::nullopt;
	}

	MoldPacket packet{};
	packet.sequence = read_u64_be(buf, MOLDUDP64_SEQNUM_OFFSET);
	packet.count = read_u16_be(buf, MOLDUDP64_MSGCOUNT_OFFSET);
	packet.length = MOLDUDP64_HEADER_LEN;

	if (packet.count == MOLDUDP64_HEARTBEAT || packet.count == MOLDUDP64_END_OF_SESSION)
	{
		return packet;
	}

	packet.messages = deframe_moldudp64(buf, buf_len);
	if (packet.messages.size() != packet.count)
	{
		return std::nullopt;
	}

	const MoldUDPMessage& last = packet.messages.back();
	packet.length = static_cast<size_t>(last.data + last.length - buf);
	return packet;
}

bool MoldSequencer::Begin(const uint64_t sequence, const uint16_t count) {
	pending_ = false;
	if (count == MOLDUDP64_END_OF_SESSION) return false;
	if (have_expected_ && sequence < expected_)
	{
		retransmissions_++;
		return false;
	}
	if (have_expected_ && sequence > expected_) gaps_++;
	sequence_ = sequence;
	next_ = sequence + count;
	pending_ = true;
	return true;
}

void MoldSequencer::End(const bool bad) {
	if (pending_ && !bad)
	{
		expected_ = next_;
		have_expected_ = true;
	}
	else if (pending_)
	{
		tainted_ = true;
		if (have_expected_ && sequence_ == expected_) expected_ = next_;
	}
	pending_ = false;
}
