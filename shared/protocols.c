#include "protocols.h"

static void write_u16_le(uint8_t *out, uint16_t value)
{
    out[0] = (uint8_t)(value & 0xffU);
    out[1] = (uint8_t)(value >> 8);
}

static uint16_t read_u16_le(const uint8_t *data)
{
    return (uint16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8));
}

bool encode_commands(uint8_t out[C2E_COMMAND_PACKET_SIZE],
                     const ModuleCommand modules[C2E_MODULE_COUNT])
{
    if (out == NULL || modules == NULL) return false;

    size_t n = 0U;
    out[n++] = C2E_COMMAND_PACKET_TYPE;
    for (size_t i = 0U; i < C2E_MODULE_COUNT; ++i)
    {
        if (modules[i].pwm_servo_angle_deg > 180U ||
            modules[i].dc_duty_percent > 100U)
            return false;

        out[n++] = modules[i].enable_power ? 1U : 0U;
        out[n++] = modules[i].pwm_servo_angle_deg;
        write_u16_le(&out[n], modules[i].sts_angle_deg);
        n += 2U;
        out[n++] = modules[i].dc_dir ? 1U : 0U;
        out[n++] = modules[i].dc_duty_percent;
    }
    return n == C2E_COMMAND_PACKET_SIZE;
}

bool decode_commands(const uint8_t *data, size_t length,
                     ModuleCommand modules[C2E_MODULE_COUNT])
{
    if (data == NULL || modules == NULL ||
        length != C2E_COMMAND_PACKET_SIZE ||
        data[0] != C2E_COMMAND_PACKET_TYPE)
        return false;

    ModuleCommand decoded[C2E_MODULE_COUNT];
    size_t n = 1U;
    for (size_t i = 0U; i < C2E_MODULE_COUNT; ++i)
    {
        if (data[n] > 1U || data[n + 1U] > 180U ||
            data[n + 4U] > 1U || data[n + 5U] > 100U)
            return false;

        decoded[i].enable_power = data[n++] != 0U;
        decoded[i].pwm_servo_angle_deg = data[n++];
        decoded[i].sts_angle_deg = read_u16_le(&data[n]);
        n += 2U;
        decoded[i].dc_dir = data[n++] != 0U;
        decoded[i].dc_duty_percent = data[n++];
    }

    for (size_t i = 0U; i < C2E_MODULE_COUNT; ++i) modules[i] = decoded[i];
    return true;
}

bool encode_telemetry(uint8_t out[C2E_TELEMETRY_PACKET_SIZE],
                      const C2ETelemetry *telemetry)
{
    if (out == NULL || telemetry == NULL) return false;

    size_t n = 0U;
    out[n++] = C2E_TELEMETRY_PACKET_TYPE;
    for (size_t i = 0U; i < C2E_MODULE_COUNT; ++i)
    {
        write_u16_le(&out[n], telemetry->cell_voltage_mv[i]);
        n += 2U;
    }
    for (size_t i = 0U; i < 4U; ++i)
    {
        const int16_t q = telemetry->quaternion_q14[i];
        if (q < -16384 || q > 16384) return false;
        write_u16_le(&out[n], (uint16_t)q);
        n += 2U;
    }
    return n == C2E_TELEMETRY_PACKET_SIZE;
}

bool decode_telemetry(const uint8_t *data, size_t length,
                      C2ETelemetry *telemetry)
{
    if (data == NULL || telemetry == NULL ||
        length != C2E_TELEMETRY_PACKET_SIZE ||
        data[0] != C2E_TELEMETRY_PACKET_TYPE)
        return false;

    C2ETelemetry decoded;
    size_t n = 1U;
    for (size_t i = 0U; i < C2E_MODULE_COUNT; ++i)
    {
        decoded.cell_voltage_mv[i] = read_u16_le(&data[n]);
        n += 2U;
    }
    for (size_t i = 0U; i < 4U; ++i)
    {
        const uint16_t raw = read_u16_le(&data[n]);
        const int32_t signed_value = (raw & 0x8000U) != 0U
                                       ? (int32_t)raw - 65536
                                       : (int32_t)raw;
        if (signed_value < -16384 || signed_value > 16384) return false;
        decoded.quaternion_q14[i] = (int16_t)signed_value;
        n += 2U;
    }

    *telemetry = decoded;
    return n == C2E_TELEMETRY_PACKET_SIZE;
}

bool encode_can_snapshot(uint8_t out[C2E_CAN_SNAPSHOT_PACKET_SIZE],
                         const C2ECanSnapshot *snapshot)
{
    if (out == NULL || snapshot == NULL) return false;

    size_t n = 0U;
    out[n++] = C2E_CAN_SNAPSHOT_PACKET_TYPE;
    for (size_t i = 0U; i < C2E_MODULE_COUNT; ++i)
    {
        const uint8_t dlc = snapshot->dlc[i];
        if (dlc != C2E_CAN_UNSEEN_DLC && dlc > 8U) return false;
        out[n++] = dlc;
        for (size_t j = 0U; j < 8U; ++j)
            out[n++] = dlc == C2E_CAN_UNSEEN_DLC ? 0xffU : snapshot->data[i][j];
    }
    return n == C2E_CAN_SNAPSHOT_PACKET_SIZE;
}

bool decode_can_snapshot(const uint8_t *data, size_t length,
                         C2ECanSnapshot *snapshot)
{
    if (data == NULL || snapshot == NULL ||
        length != C2E_CAN_SNAPSHOT_PACKET_SIZE ||
        data[0] != C2E_CAN_SNAPSHOT_PACKET_TYPE)
        return false;

    C2ECanSnapshot decoded;
    size_t n = 1U;
    for (size_t i = 0U; i < C2E_MODULE_COUNT; ++i)
    {
        const uint8_t dlc = data[n++];
        if (dlc != C2E_CAN_UNSEEN_DLC && dlc > 8U) return false;
        decoded.dlc[i] = dlc;
        for (size_t j = 0U; j < 8U; ++j)
            decoded.data[i][j] = data[n++];
    }

    *snapshot = decoded;
    return n == C2E_CAN_SNAPSHOT_PACKET_SIZE;
}
