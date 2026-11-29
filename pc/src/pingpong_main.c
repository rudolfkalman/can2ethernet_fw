#define _POSIX_C_SOURCE 200112L

#include "pingpong.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define DEFAULT_BOARD_IP "192.168.1.107"
#define DEFAULT_BOARD_PORT 5000U
#define DEFAULT_PACKET_COUNT 10U

static bool parse_unsigned(const char *text, unsigned long min,
                           unsigned long max, unsigned long *value)
{
    char *end = NULL;
    errno = 0;
    unsigned long parsed = strtoul(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' ||
        parsed < min || parsed > max)
        return false;
    *value = parsed;
    return true;
}

int main(int argc, char **argv)
{
    const char *board_ip = DEFAULT_BOARD_IP;
    unsigned long board_port = DEFAULT_BOARD_PORT;
    unsigned long packet_count = DEFAULT_PACKET_COUNT;

    if (argc > 4)
    {
        fprintf(stderr, "Usage: %s [board-ip [port [packet-count]]]\n", argv[0]);
        return EXIT_FAILURE;
    }
    if (argc >= 2) board_ip = argv[1];
    if (argc >= 3 && !parse_unsigned(argv[2], 1U, 65535U, &board_port))
    {
        fprintf(stderr, "Invalid UDP port: %s\n", argv[2]);
        return EXIT_FAILURE;
    }
    if (argc >= 4 && !parse_unsigned(argv[3], 1U, 1000000U, &packet_count))
    {
        fprintf(stderr, "Invalid packet count: %s\n", argv[3]);
        return EXIT_FAILURE;
    }

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
    {
        perror("socket");
        return EXIT_FAILURE;
    }

    const struct timeval timeout = {.tv_sec = 1, .tv_usec = 0};
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0)
    {
        perror("setsockopt(SO_RCVTIMEO)");
        close(fd);
        return EXIT_FAILURE;
    }

    struct sockaddr_in board = {0};
    board.sin_family = AF_INET;
    board.sin_port = htons((uint16_t)board_port);
    if (inet_pton(AF_INET, board_ip, &board.sin_addr) != 1)
    {
        fprintf(stderr, "Invalid IPv4 address: %s\n", board_ip);
        close(fd);
        return EXIT_FAILURE;
    }

    printf("Ping-pong with %s:%lu, %lu packets\n",
           board_ip, board_port, packet_count);
    unsigned long received_count = 0U;
    for (uint32_t sequence = 0U; sequence < (uint32_t)packet_count; ++sequence)
    {
        uint8_t request[C2E_PINGPONG_PACKET_SIZE];
        uint8_t reply[C2E_PINGPONG_PACKET_SIZE];
        c2e_pingpong_make_request(request, sequence);

        ssize_t sent = sendto(fd, request, sizeof(request), 0,
                              (const struct sockaddr *)&board, sizeof(board));
        if (sent != (ssize_t)sizeof(request))
        {
            perror("sendto");
            close(fd);
            return EXIT_FAILURE;
        }

        struct sockaddr_in source = {0};
        socklen_t source_length = sizeof(source);
        ssize_t received = recvfrom(fd, reply, sizeof(reply), 0,
                                   (struct sockaddr *)&source, &source_length);
        if (received < 0)
        {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                printf("seq=%u timeout\n", sequence);
            else
                perror("recvfrom");
            continue;
        }

        if (c2e_pingpong_check_echo(reply, (size_t)received, sequence))
        {
            char source_ip[INET_ADDRSTRLEN] = {0};
            (void)inet_ntop(AF_INET, &source.sin_addr, source_ip, sizeof(source_ip));
            printf("seq=%u echo OK from %s:%u (%zd bytes)\n",
                   sequence, source_ip, ntohs(source.sin_port), received);
            ++received_count;
        }
        else
        {
            printf("seq=%u invalid echo (%zd bytes)\n", sequence, received);
        }
    }

    close(fd);
    printf("Result: %lu/%lu replies valid\n", received_count, packet_count);
    return received_count == packet_count ? EXIT_SUCCESS : EXIT_FAILURE;
}
