#include "pingpong.h"

#define PACKET_TYPE_REQUEST 0x10U
#define PAYLOAD_OFFSET      9U
#define PAYLOAD_SIZE        (C2E_PINGPONG_PACKET_SIZE - PAYLOAD_OFFSET)

static const uint8_t magic[4] = {'C', '2', 'E', 'P'};

static void write_sequence(uint8_t *out, uint32_t sequence)
{
    out[0] = (uint8_t)sequence;
    out[1] = (uint8_t)(sequence >> 8);
    out[2] = (uint8_t)(sequence >> 16);
    out[3] = (uint8_t)(sequence >> 24);
}

static uint32_t read_sequence(const uint8_t *in)
{
    return (uint32_t)in[0] |
           ((uint32_t)in[1] << 8) |
           ((uint32_t)in[2] << 16) |
           ((uint32_t)in[3] << 24);
}

static void make_packet(uint8_t packet[C2E_PINGPONG_PACKET_SIZE],
                        uint8_t type, uint32_t sequence, uint8_t seed)
{
    for (size_t i = 0U; i < sizeof(magic); ++i) packet[i] = magic[i];
    packet[4] = type;
    write_sequence(&packet[5], sequence);
    for (size_t i = 0U; i < PAYLOAD_SIZE; ++i)
        packet[PAYLOAD_OFFSET + i] = (uint8_t)(seed + sequence + i);
}

static bool check_packet(const uint8_t *packet, size_t length,
                         uint8_t type, uint32_t sequence, uint8_t seed)
{
    if (packet == NULL || length != C2E_PINGPONG_PACKET_SIZE ||
        packet[4] != type || read_sequence(&packet[5]) != sequence)
        return false;
    for (size_t i = 0U; i < sizeof(magic); ++i)
        if (packet[i] != magic[i]) return false;
    for (size_t i = 0U; i < PAYLOAD_SIZE; ++i)
        if (packet[PAYLOAD_OFFSET + i] != (uint8_t)(seed + sequence + i))
            return false;
    return true;
}

void c2e_pingpong_make_request(uint8_t packet[C2E_PINGPONG_PACKET_SIZE],
                               uint32_t sequence)
{
    if (packet != NULL) make_packet(packet, PACKET_TYPE_REQUEST, sequence, 0x20U);
}

bool c2e_pingpong_check_echo(const uint8_t *echo, size_t echo_length,
                             uint32_t expected_sequence)
{
    return check_packet(echo, echo_length, PACKET_TYPE_REQUEST,
                        expected_sequence, 0x20U);
}
