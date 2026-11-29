#define _POSIX_C_SOURCE 200112L

#include "protocols.h"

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

static bool parse_unsigned(const char *text, unsigned long max,
                           unsigned long *value)
{
    char *end = NULL;
    errno = 0;
    unsigned long parsed = strtoul(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || parsed > max)
        return false;
    *value = parsed;
    return true;
}

static bool send_commands(int fd, const struct sockaddr_in *board,
                          const ModuleCommand modules[C2E_MODULE_COUNT])
{
    uint8_t packet[C2E_COMMAND_PACKET_SIZE];
    if (!encode_commands(packet, modules))
    {
        fprintf(stderr, "Command values are outside protocol limits.\n");
        return false;
    }

    const ssize_t sent = sendto(fd, packet, sizeof(packet), 0,
                                (const struct sockaddr *)board, sizeof(*board));
    if (sent != (ssize_t)sizeof(packet))
    {
        perror("sendto");
        return false;
    }
    char destination_ip[INET_ADDRSTRLEN] = {0};
    (void)inet_ntop(AF_INET, &board->sin_addr,
                    destination_ip, sizeof(destination_ip));
    printf("Sent %u-byte command packet to %s:%u\n",
           (unsigned int)sizeof(packet), destination_ip,
           (unsigned int)ntohs(board->sin_port));

    uint8_t echo[C2E_COMMAND_PACKET_SIZE];
    struct sockaddr_in source = {0};
    socklen_t source_length = sizeof(source);
    const ssize_t received = recvfrom(fd, echo, sizeof(echo), 0,
                                     (struct sockaddr *)&source, &source_length);
    if (received < 0)
    {
        if (errno == EAGAIN || errno == EWOULDBLOCK)
            puts("MCU echo timeout (packet was sent, but no echo was received)");
        else
            perror("recvfrom echo");
        return false;
    }
    if (received == (ssize_t)sizeof(packet) &&
        memcmp(echo, packet, sizeof(packet)) == 0 &&
        source.sin_addr.s_addr == board->sin_addr.s_addr)
    {
        puts("MCU echo: command packet returned unchanged");
        return true;
    }
    printf("Unexpected or modified UDP echo (%zd bytes)\n", received);
    return false;
}

static void show_commands(const ModuleCommand modules[C2E_MODULE_COUNT])
{
    puts("Module  Enable  PWM-deg  STS-deg  DC-dir  DC-duty");
    for (size_t i = 0U; i < C2E_MODULE_COUNT; ++i)
    {
        printf("%6u  %6u  %7u  %7u  %6u  %7u\n",
               (unsigned int)(i + 1U),
               modules[i].enable_power ? 1U : 0U,
               (unsigned int)modules[i].pwm_servo_angle_deg,
               (unsigned int)modules[i].sts_angle_deg,
               modules[i].dc_dir ? 1U : 0U,
               (unsigned int)modules[i].dc_duty_percent);
    }
}

static void print_usage(const char *program)
{
    printf("Usage: %s [board-ip [port]]\n", program);
    puts("Commands:");
    puts("  set <module 1-5> <enable 0|1> <pwm-deg 0-180>"
         " <sts-deg 0-65535> <dc-dir 0|1> <dc-duty 0-100>");
    puts("  send   send all current module values");
    puts("  show   display current values");
    puts("  quit   exit");
    puts("Example: set 1 1 90 2048 0 35");
}

static bool apply_set(char *line, ModuleCommand modules[C2E_MODULE_COUNT],
                      size_t *module_index)
{
    char *tokens[8] = {0};
    size_t token_count = 0U;
    for (char *token = strtok(line, " \t\r\n"); token != NULL;
         token = strtok(NULL, " \t\r\n"))
    {
        if (token_count == sizeof(tokens) / sizeof(tokens[0])) return false;
        tokens[token_count++] = token;
    }
    if (token_count != 7U || strcmp(tokens[0], "set") != 0) return false;

    unsigned long values[6];
    const unsigned long max_values[6] = {5U, 1U, 180U, 65535U, 1U, 100U};
    for (size_t i = 0U; i < 6U; ++i)
        if (!parse_unsigned(tokens[i + 1U], max_values[i], &values[i])) return false;
    if (values[0] == 0U) return false;

    *module_index = (size_t)(values[0] - 1U);
    modules[*module_index].enable_power = values[1] != 0U;
    modules[*module_index].pwm_servo_angle_deg = (uint8_t)values[2];
    modules[*module_index].sts_angle_deg = (uint16_t)values[3];
    modules[*module_index].dc_dir = values[4] != 0U;
    modules[*module_index].dc_duty_percent = (uint8_t)values[5];
    return true;
}

int main(int argc, char **argv)
{
    const char *board_ip = DEFAULT_BOARD_IP;
    unsigned long board_port = DEFAULT_BOARD_PORT;
    if (argc > 3)
    {
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }
    if (argc >= 2) board_ip = argv[1];
    if (argc >= 3 && !parse_unsigned(argv[2], 65535U, &board_port))
    {
        fprintf(stderr, "Invalid UDP port: %s\n", argv[2]);
        return EXIT_FAILURE;
    }
    if (board_port == 0U)
    {
        fprintf(stderr, "UDP port must be 1-65535.\n");
        return EXIT_FAILURE;
    }

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
    {
        perror("socket");
        return EXIT_FAILURE;
    }
    const struct timeval timeout = {.tv_sec = 0, .tv_usec = 500000};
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

    ModuleCommand modules[C2E_MODULE_COUNT] = {0};
    print_usage(argv[0]);
    show_commands(modules);
    char line[256];
    while (fputs("c2e> ", stdout), fflush(stdout), fgets(line, sizeof(line), stdin) != NULL)
    {
        char command[16] = {0};
        if (sscanf(line, "%15s", command) != 1) continue;
        if (strcmp(command, "quit") == 0 || strcmp(command, "exit") == 0) break;
        if (strcmp(command, "show") == 0)
        {
            show_commands(modules);
            continue;
        }
        if (strcmp(command, "send") == 0)
        {
            (void)send_commands(fd, &board, modules);
            continue;
        }
        if (strcmp(command, "set") == 0)
        {
            size_t module_index;
            if (!apply_set(line, modules, &module_index))
            {
                puts("Invalid set command. Type the example shown in help.");
                continue;
            }
            printf("Updated module %u; sending all five module values.\n",
                   (unsigned int)(module_index + 1U));
            (void)send_commands(fd, &board, modules);
            continue;
        }
        puts("Unknown command. Use set, send, show, or quit.");
    }

    close(fd);
    return EXIT_SUCCESS;
}
