#ifndef W5500_H
#define W5500_H

#include <stdbool.h>
#include <stdint.h>

bool W5500_Init(void);
void W5500_Poll(void);
bool W5500_ReceiveUdp(uint8_t *data, uint16_t capacity, uint16_t *length,
                      uint8_t source_ip[4], uint16_t *source_port);
bool W5500_SendUdp(const uint8_t *data, uint16_t length,
                   const uint8_t destination_ip[4], uint16_t destination_port);
bool W5500_LinkIsUp(void);
uint32_t W5500_GetPingCount(void);
uint8_t W5500_GetVersion(void);
uint8_t W5500_GetModeRegister(void);
uint8_t W5500_GetPhyRegister(void);
uint8_t W5500_GetSocketStatus(void);
uint8_t W5500_GetSocketMode(void);
uint8_t W5500_GetSocketProtocol(void);
uint8_t W5500_GetSocketCommand(void);
uint8_t W5500_GetUdpSocketStatus(void);
bool W5500_SpiTransfersOk(void);

#endif
