#ifndef CAN2ETHERNET_PROTOCOLS_H
#define CAN2ETHERNET_PROTOCOLS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define C2E_MODULE_COUNT 5U
#define C2E_COMMAND_CAN_ID_BASE 0x101U

#define C2E_COMMAND_PACKET_TYPE 0x00U
#define C2E_TELEMETRY_PACKET_TYPE 0x01U
#define C2E_CAN_SNAPSHOT_PACKET_TYPE 0x02U
#define C2E_CAN_UNSEEN_DLC 0xffU

#define C2E_COMMAND_PACKET_SIZE (1U + C2E_MODULE_COUNT * 6U)
#define C2E_TELEMETRY_PACKET_SIZE (1U + C2E_MODULE_COUNT * 2U + 4U * 2U)
#define C2E_CAN_SNAPSHOT_PACKET_SIZE (1U + C2E_MODULE_COUNT * 9U)

typedef struct {
    bool enable_power;
    uint8_t pwm_servo_angle_deg;
    uint16_t sts_angle_deg;
    bool dc_dir;
    uint8_t dc_duty_percent;
} ModuleCommand;

/* Quaternion components are signed Q14 values: -1.0 .. +1.0 maps to
 * -16384 .. +16384. Module index in arrays is module number minus one. */
typedef struct {
    uint16_t cell_voltage_mv[C2E_MODULE_COUNT];
    int16_t quaternion_q14[4];
} C2ETelemetry;

/* Slot 0..4 maps to standard CAN IDs 0x101..0x105. DLC 0xff means unseen;
 * its corresponding data bytes are 0xff. */
typedef struct {
    uint8_t dlc[C2E_MODULE_COUNT];
    uint8_t data[C2E_MODULE_COUNT][8];
} C2ECanSnapshot;

/* Encode/decode the fixed-size UDP payloads. Multi-byte values use
 * little-endian byte order. Return false for invalid values or packet shape. */
bool encode_commands(uint8_t out[C2E_COMMAND_PACKET_SIZE],
                     const ModuleCommand modules[C2E_MODULE_COUNT]);
bool decode_commands(const uint8_t *data, size_t length,
                     ModuleCommand modules[C2E_MODULE_COUNT]);

bool encode_telemetry(uint8_t out[C2E_TELEMETRY_PACKET_SIZE],
                      const C2ETelemetry *telemetry);
bool decode_telemetry(const uint8_t *data, size_t length,
                      C2ETelemetry *telemetry);
bool encode_can_snapshot(uint8_t out[C2E_CAN_SNAPSHOT_PACKET_SIZE],
                         const C2ECanSnapshot *snapshot);
bool decode_can_snapshot(const uint8_t *data, size_t length,
                         C2ECanSnapshot *snapshot);

#endif
