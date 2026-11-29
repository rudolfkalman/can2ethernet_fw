#ifndef C2E_PINGPONG_H
#define C2E_PINGPONG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define C2E_PINGPONG_PACKET_SIZE 25U

void c2e_pingpong_make_request(uint8_t packet[C2E_PINGPONG_PACKET_SIZE],
                               uint32_t sequence);
bool c2e_pingpong_check_echo(const uint8_t *echo, size_t echo_length,
                             uint32_t expected_sequence);

#endif
