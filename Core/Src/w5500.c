#include "main.h"
#include "w5500.h"

#include <string.h>

extern SPI_HandleTypeDef hspi1;

#define W5500_CS_PORT GPIOB
#define W5500_CS_PIN  GPIO_PIN_0
#define W5500_RST_PORT GPIOB
#define W5500_RST_PIN GPIO_PIN_2

#define W5500_BSB_COMMON 0U
#define W5500_BSB_S0_REG 1U
#define W5500_BSB_S0_TX  2U
#define W5500_BSB_S0_RX  3U
#define W5500_BSB_S1_REG 5U
#define W5500_BSB_S1_TX  6U
#define W5500_BSB_S1_RX 7U
#define W5500_READ  0x00U
#define W5500_WRITE 0x04U

#define REG_MR       0x0000U
#define REG_GAR      0x0001U
#define REG_SUBR     0x0005U
#define REG_SHAR     0x0009U
#define REG_SIPR     0x000FU
#define REG_PHYCFGR  0x002EU
#define REG_VERSIONR 0x0039U

#define S0_MR        0x0000U
#define S0_CR        0x0001U
#define S0_SR        0x0003U
#define S0_PROTO     0x0014U
#define S0_RX_RSR    0x0026U
#define S0_RX_RD     0x0028U
#define S0_TX_WR     0x0024U
#define S0_DIPR      0x000CU
#define S0_RXBUF_SIZE 0x001EU
#define S0_TXBUF_SIZE 0x001FU
#define S1_PORT      0x0004U
#define S1_CR        0x0001U
#define S1_SR        0x0003U
#define S1_RX_RSR    0x0026U
#define S1_RX_RD     0x0028U
#define S1_TX_FSR    0x0020U
#define S1_TX_WR     0x0024U
#define S1_DIPR      0x000CU
#define S1_DPORT     0x0010U
#define S1_IR        0x0002U
#define S1_RXBUF_SIZE 0x001EU
#define S1_TXBUF_SIZE 0x001FU

#define CMD_OPEN     0x01U
#define CMD_SEND     0x20U
#define CMD_RECV     0x40U
#define MODE_IPRAW   0x03U
#define MODE_UDP     0x02U
#define STATUS_IPRAW 0x32U
#define STATUS_UDP   0x22U
#define SOCKET_BUF_SIZE 2048U
#define UDP_LISTEN_PORT 5000U

static uint8_t version;
static uint32_t ping_count;
static bool spi_transfers_ok = true;

static void cs_low(void) { HAL_GPIO_WritePin(W5500_CS_PORT, W5500_CS_PIN, GPIO_PIN_RESET); }
static void cs_high(void) { HAL_GPIO_WritePin(W5500_CS_PORT, W5500_CS_PIN, GPIO_PIN_SET); }

static bool spi_xfer(const uint8_t *tx, uint8_t *rx, uint16_t size)
{
  if (HAL_SPI_TransmitReceive(&hspi1, (uint8_t *)tx, rx, size, 100U) == HAL_OK) return true;
  spi_transfers_ok = false;
  return false;
}

static bool reg_read(uint8_t block, uint16_t address, uint8_t *data, uint16_t size)
{
  uint8_t header[3] = {(uint8_t)(address >> 8), (uint8_t)address,
                       (uint8_t)((block << 3) | W5500_READ)};
  uint8_t discard[3];
  uint8_t dummy[32] = {0};
  uint8_t rx[32];

  cs_low();
  bool ok = spi_xfer(header, discard, sizeof(header));
  while (ok && size != 0U)
  {
    uint16_t chunk = size > sizeof(dummy) ? sizeof(dummy) : size;
    ok = spi_xfer(dummy, rx, chunk);
    if (ok)
    {
      memcpy(data, rx, chunk);
      data += chunk;
      size = (uint16_t)(size - chunk);
    }
  }
  cs_high();
  return ok;
}

static bool reg_write(uint8_t block, uint16_t address, const uint8_t *data, uint16_t size)
{
  uint8_t header[3] = {(uint8_t)(address >> 8), (uint8_t)address,
                       (uint8_t)((block << 3) | W5500_WRITE)};
  uint8_t discard[3];
  uint8_t rx[32];

  cs_low();
  bool ok = spi_xfer(header, discard, sizeof(header));
  while (ok && size != 0U)
  {
    uint16_t chunk = size > sizeof(rx) ? sizeof(rx) : size;
    ok = spi_xfer(data, rx, chunk);
    if (ok)
    {
      data += chunk;
      size = (uint16_t)(size - chunk);
    }
  }
  cs_high();
  return ok;
}

static uint8_t read8(uint8_t block, uint16_t address)
{
  uint8_t value = 0U;
  (void)reg_read(block, address, &value, 1U);
  return value;
}

static uint16_t read16(uint8_t block, uint16_t address)
{
  uint8_t value[2] = {0U, 0U};
  (void)reg_read(block, address, value, 2U);
  return (uint16_t)(((uint16_t)value[0] << 8) | value[1]);
}

static void write8(uint8_t block, uint16_t address, uint8_t value)
{
  (void)reg_write(block, address, &value, 1U);
}

static void write16(uint8_t block, uint16_t address, uint16_t value)
{
  uint8_t data[2] = {(uint8_t)(value >> 8), (uint8_t)value};
  (void)reg_write(block, address, data, sizeof(data));
}

static bool wait_command(uint8_t block, uint16_t command_reg)
{
  uint32_t start = HAL_GetTick();
  while (read8(block, command_reg) != 0U)
  {
    if ((uint32_t)(HAL_GetTick() - start) > 20U) return false;
  }
  return true;
}

static bool issue_command(uint8_t block, uint16_t command_reg, uint8_t command)
{
  write8(block, command_reg, command);
  return wait_command(block, command_reg);
}

static uint16_t rx_size(uint8_t block, uint16_t size_reg)
{
  uint16_t a, b;
  do { a = read16(block, size_reg); b = read16(block, size_reg); } while (a != b);
  return a;
}

static bool ring_read(uint8_t block, uint16_t pointer, uint8_t *data, uint16_t size)
{
  uint16_t offset = pointer & (SOCKET_BUF_SIZE - 1U);
  uint16_t first = size;
  if ((uint32_t)offset + size > SOCKET_BUF_SIZE) first = (uint16_t)(SOCKET_BUF_SIZE - offset);
  if (!reg_read(block, offset, data, first)) return false;
  if (first != size) return reg_read(block, 0U, data + first, (uint16_t)(size - first));
  return true;
}

static bool ring_write(uint8_t block, uint16_t pointer,
                       const uint8_t *data, uint16_t size)
{
  uint16_t offset = pointer & (SOCKET_BUF_SIZE - 1U);
  uint16_t first = size;
  if ((uint32_t)offset + size > SOCKET_BUF_SIZE) first = (uint16_t)(SOCKET_BUF_SIZE - offset);
  if (!reg_write(block, offset, data, first)) return false;
  if (first != size) return reg_write(block, 0U, data + first, (uint16_t)(size - first));
  return true;
}

static uint16_t checksum(const uint8_t *data, uint16_t length)
{
  uint32_t sum = 0U;
  while (length > 1U)
  {
    sum += ((uint16_t)data[0] << 8) | data[1];
    data += 2;
    length = (uint16_t)(length - 2U);
  }
  if (length != 0U) sum += (uint16_t)data[0] << 8;
  while (sum >> 16) sum = (sum & 0xFFFFU) + (sum >> 16);
  return (uint16_t)~sum;
}

static void respond_to_ping(void)
{
  uint16_t available = rx_size(W5500_BSB_S0_REG, S0_RX_RSR);
  if (available < 6U) return;

  uint16_t read_pointer = read16(W5500_BSB_S0_REG, S0_RX_RD);
  uint8_t header[6];
  if (!ring_read(W5500_BSB_S0_RX, read_pointer, header, sizeof(header))) return;
  uint16_t packet_length = (uint16_t)(((uint16_t)header[4] << 8) | header[5]);
  if (packet_length < 8U || packet_length > 1500U || available < (uint16_t)(packet_length + 6U))
  {
    write16(W5500_BSB_S0_REG, S0_RX_RD, (uint16_t)(read_pointer + available));
    (void)issue_command(W5500_BSB_S0_REG, S0_CR, CMD_RECV);
    return;
  }

  uint8_t packet[1500];
  if (!ring_read(W5500_BSB_S0_RX, (uint16_t)(read_pointer + 6U), packet, packet_length)) return;
  write16(W5500_BSB_S0_REG, S0_RX_RD, (uint16_t)(read_pointer + packet_length + 6U));
  (void)issue_command(W5500_BSB_S0_REG, S0_CR, CMD_RECV);

  if ((packet[0] != 8U) || (packet[1] != 0U)) return; /* ICMP echo request */
  packet[0] = 0U;                                     /* ICMP echo reply */
  packet[2] = 0U;
  packet[3] = 0U;
  uint16_t sum = checksum(packet, packet_length);
  packet[2] = (uint8_t)(sum >> 8);
  packet[3] = (uint8_t)sum;

  uint8_t destination[4];
  memcpy(destination, header, sizeof(destination));
  (void)reg_write(W5500_BSB_S0_REG, S0_DIPR, destination, sizeof(destination));
  uint16_t tx_pointer = read16(W5500_BSB_S0_REG, S0_TX_WR);
  if (!ring_write(W5500_BSB_S0_TX, tx_pointer, packet, packet_length)) return;
  write16(W5500_BSB_S0_REG, S0_TX_WR, (uint16_t)(tx_pointer + packet_length));
  write8(W5500_BSB_S0_REG, 0x0002U, 0x1CU); /* clear prior SEND_OK/timeout/RECV flags */
  if (issue_command(W5500_BSB_S0_REG, S0_CR, CMD_SEND))
  {
    uint32_t started = HAL_GetTick();
    while ((uint32_t)(HAL_GetTick() - started) < 100U)
    {
      uint8_t interrupt = read8(W5500_BSB_S0_REG, 0x0002U);
      if ((interrupt & 0x10U) != 0U)
      {
        write8(W5500_BSB_S0_REG, 0x0002U, 0x10U);
        ping_count++;
        break;
      }
      if ((interrupt & 0x08U) != 0U)
      {
        write8(W5500_BSB_S0_REG, 0x0002U, 0x08U);
        break;
      }
    }
  }
}

bool W5500_Init(void)
{
  GPIO_InitTypeDef gpio = {0};
  __HAL_RCC_GPIOB_CLK_ENABLE();
  HAL_GPIO_WritePin(W5500_CS_PORT, W5500_CS_PIN, GPIO_PIN_SET);
  HAL_GPIO_WritePin(W5500_RST_PORT, W5500_RST_PIN, GPIO_PIN_RESET);
  gpio.Pin = W5500_CS_PIN | W5500_RST_PIN;
  gpio.Mode = GPIO_MODE_OUTPUT_PP;
  gpio.Pull = GPIO_NOPULL;
  gpio.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(GPIOB, &gpio);
  HAL_Delay(2U);
  HAL_GPIO_WritePin(W5500_RST_PORT, W5500_RST_PIN, GPIO_PIN_SET);
  HAL_Delay(10U);

  uint8_t reset = 0x80U;
  if (!reg_write(W5500_BSB_COMMON, REG_MR, &reset, 1U)) return false;
  HAL_Delay(2U);
  version = read8(W5500_BSB_COMMON, REG_VERSIONR);
  if (version != 0x04U) return false;

  /* Isolated point-to-point test network: host 192.168.1.1/24, W5500 .107. */
  const uint8_t gateway[4] = {192U, 168U, 1U, 1U};
  const uint8_t subnet[4]  = {255U, 255U, 255U, 0U};
  const uint8_t mac[6]     = {0x02U, 0x55U, 0x50U, 0x00U, 0x00U, 0x01U};
  const uint8_t ip[4]      = {192U, 168U, 1U, 107U};
  if (!reg_write(W5500_BSB_COMMON, REG_GAR, gateway, sizeof(gateway)) ||
      !reg_write(W5500_BSB_COMMON, REG_SUBR, subnet, sizeof(subnet)) ||
      !reg_write(W5500_BSB_COMMON, REG_SHAR, mac, sizeof(mac)) ||
      !reg_write(W5500_BSB_COMMON, REG_SIPR, ip, sizeof(ip))) return false;

  write8(W5500_BSB_S0_REG, S0_RXBUF_SIZE, 2U);
  write8(W5500_BSB_S0_REG, S0_TXBUF_SIZE, 2U);
  write8(W5500_BSB_S0_REG, S0_MR, MODE_IPRAW);
  write8(W5500_BSB_S0_REG, S0_PROTO, 1U); /* ICMP */
  write8(W5500_BSB_S0_REG, S0_CR, CMD_OPEN);
  uint32_t started = HAL_GetTick();
  while ((uint32_t)(HAL_GetTick() - started) < 20U && read8(W5500_BSB_S0_REG, S0_SR) != STATUS_IPRAW) {}
  if (read8(W5500_BSB_S0_REG, S0_SR) != STATUS_IPRAW) return false;

  /* UDP receive socket for talk-test packets sent from the PC to port 5000. */
  write8(W5500_BSB_S1_REG, S1_RXBUF_SIZE, 2U);
  write8(W5500_BSB_S1_REG, S1_TXBUF_SIZE, 2U);
  write8(W5500_BSB_S1_REG, 0x0000U, MODE_UDP);
  write16(W5500_BSB_S1_REG, S1_PORT, UDP_LISTEN_PORT);
  if (!issue_command(W5500_BSB_S1_REG, S1_CR, CMD_OPEN)) return false;
  started = HAL_GetTick();
  while ((uint32_t)(HAL_GetTick() - started) < 20U && read8(W5500_BSB_S1_REG, S1_SR) != STATUS_UDP) {}
  return read8(W5500_BSB_S1_REG, S1_SR) == STATUS_UDP;
}

void W5500_Poll(void)
{
  if (read8(W5500_BSB_S0_REG, S0_SR) == STATUS_IPRAW) respond_to_ping();
}

bool W5500_ReceiveUdp(uint8_t *data, uint16_t capacity, uint16_t *length,
                      uint8_t source_ip[4], uint16_t *source_port)
{
  uint16_t available = rx_size(W5500_BSB_S1_REG, S1_RX_RSR);
  if (available < 8U) return false;

  uint16_t read_pointer = read16(W5500_BSB_S1_REG, S1_RX_RD);
  uint8_t header[8];
  if (!ring_read(W5500_BSB_S1_RX, read_pointer, header, sizeof(header))) return false;
  uint16_t packet_length = (uint16_t)(((uint16_t)header[6] << 8) | header[7]);
  if ((uint32_t)packet_length + sizeof(header) > available)
  {
    /* Discard a malformed/incomplete datagram so the receive ring can recover. */
    write16(W5500_BSB_S1_REG, S1_RX_RD, (uint16_t)(read_pointer + available));
    (void)issue_command(W5500_BSB_S1_REG, S1_CR, CMD_RECV);
    return false;
  }

  uint16_t copy_length = packet_length < capacity ? packet_length : capacity;
  if (copy_length != 0U &&
      !ring_read(W5500_BSB_S1_RX, (uint16_t)(read_pointer + sizeof(header)), data, copy_length))
    return false;
  memcpy(source_ip, header, 4U);
  *source_port = (uint16_t)(((uint16_t)header[4] << 8) | header[5]);
  *length = copy_length;
  write16(W5500_BSB_S1_REG, S1_RX_RD, (uint16_t)(read_pointer + sizeof(header) + packet_length));
  (void)issue_command(W5500_BSB_S1_REG, S1_CR, CMD_RECV);
  return true;
}

bool W5500_SendUdp(const uint8_t *data, uint16_t length,
                   const uint8_t destination_ip[4], uint16_t destination_port)
{
  if (data == NULL || destination_ip == NULL || length == 0U ||
      length > SOCKET_BUF_SIZE ||
      read8(W5500_BSB_S1_REG, S1_SR) != STATUS_UDP)
    return false;

  if (rx_size(W5500_BSB_S1_REG, S1_TX_FSR) < length) return false;

  if (!reg_write(W5500_BSB_S1_REG, S1_DIPR, destination_ip, 4U)) return false;
  write16(W5500_BSB_S1_REG, S1_DPORT, destination_port);

  uint16_t tx_pointer = read16(W5500_BSB_S1_REG, S1_TX_WR);
  if (!ring_write(W5500_BSB_S1_TX, tx_pointer, data, length)) return false;
  write16(W5500_BSB_S1_REG, S1_TX_WR, (uint16_t)(tx_pointer + length));

  /* Clear previous SEND_OK/TIMEOUT/RECV flags before starting this datagram. */
  write8(W5500_BSB_S1_REG, S1_IR, 0x1CU);
  if (!issue_command(W5500_BSB_S1_REG, S1_CR, CMD_SEND)) return false;

  const uint32_t started = HAL_GetTick();
  while ((uint32_t)(HAL_GetTick() - started) < 100U)
  {
    const uint8_t interrupt = read8(W5500_BSB_S1_REG, S1_IR);
    if ((interrupt & 0x10U) != 0U)
    {
      write8(W5500_BSB_S1_REG, S1_IR, 0x10U);
      return true;
    }
    if ((interrupt & 0x08U) != 0U)
    {
      write8(W5500_BSB_S1_REG, S1_IR, 0x08U);
      return false;
    }
  }
  return false;
}

bool W5500_LinkIsUp(void) { return (read8(W5500_BSB_COMMON, REG_PHYCFGR) & 0x01U) != 0U; }
uint32_t W5500_GetPingCount(void) { return ping_count; }
uint8_t W5500_GetVersion(void) { return version; }
uint8_t W5500_GetModeRegister(void) { return read8(W5500_BSB_COMMON, REG_MR); }
uint8_t W5500_GetPhyRegister(void) { return read8(W5500_BSB_COMMON, REG_PHYCFGR); }
uint8_t W5500_GetSocketStatus(void) { return read8(W5500_BSB_S0_REG, S0_SR); }
uint8_t W5500_GetSocketMode(void) { return read8(W5500_BSB_S0_REG, S0_MR); }
uint8_t W5500_GetSocketProtocol(void) { return read8(W5500_BSB_S0_REG, S0_PROTO); }
uint8_t W5500_GetSocketCommand(void) { return read8(W5500_BSB_S0_REG, S0_CR); }
uint8_t W5500_GetUdpSocketStatus(void) { return read8(W5500_BSB_S1_REG, S1_SR); }
bool W5500_SpiTransfersOk(void) { return spi_transfers_ok; }
