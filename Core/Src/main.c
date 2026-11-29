#include "main.h"
#include "usb_device.h"
#include "usbd_cdc_if.h"
#include "w5500.h"
#include "protocols.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define C2E_TEST_ENABLED 0U
#if C2E_TEST_ENABLED
#define CAN_TEST_ID 0x124U
#define CAN_TEST_PERIOD_MS 500U
#define CAN_TX_TIMEOUT_MS 100U
#endif
#define MCU_HEARTBEAT_TOGGLE_MS 500U
#define W5500_ERROR_TOGGLE_MS 100U

DMA_HandleTypeDef hdma_adc1;
TIM_HandleTypeDef htim1;
FDCAN_HandleTypeDef hfdcan1;
SPI_HandleTypeDef hspi1;
extern USBD_HandleTypeDef hUsbDeviceFS;

void SystemClock_Config(void);
void Error_Handler(void);
static void LED_Init(void);
static void SPI1_Init(void);
static void FDCAN1_Init(void);
static bool USB_CDC_Print(const char *message);
static void CAN_CommandTxPoll(void);
#if C2E_TEST_ENABLED
static bool CAN_Send_Test_Frame(uint32_t sequence);
static void USB_CDC_Report(uint32_t sequence, bool tx_ok);
#endif

unsigned long udp_rx_count = 0;
static C2ECanSnapshot can_snapshot;
static bool can_snapshot_dirty = true;
static uint8_t pc_peer_ip[4];
static bool pc_peer_known;
static ModuleCommand received_commands[C2E_MODULE_COUNT];
static char pending_command_log[128];
static bool command_log_pending;
static bool can_command_pending;
static uint8_t can_command_next_module;
static uint32_t can_command_tx_queued;

static uint8_t CAN_DlcToLength(uint32_t dlc);
static void CAN_RxPoll(void);

int main(void)
{
  uint32_t last_led_toggle = 0U;
  uint32_t last_status = 0U;
  uint32_t last_w5500_led_toggle = 0U;
  HAL_Init();
  SystemClock_Config();
  LED_Init();
  MX_USB_Device_Init();
  SPI1_Init();
  FDCAN1_Init();

  bool w5500_ok = W5500_Init();

  for (size_t i = 0U; i < C2E_MODULE_COUNT; ++i)
  {
    can_snapshot.dlc[i] = C2E_CAN_UNSEEN_DLC;
    memset(can_snapshot.data[i], 0xff, sizeof(can_snapshot.data[i]));
  }
  uint32_t last_can_udp_tx = HAL_GetTick();

  for (;;)
  {
    const uint32_t now = HAL_GetTick();

    CAN_RxPoll();
    CAN_CommandTxPoll();

#if C2E_TEST_ENABLED
    static uint32_t test_sequence;
    static uint32_t last_can_test;
    if ((uint32_t)(now - last_can_test) >= CAN_TEST_PERIOD_MS)
    {
      const bool tx_ok = CAN_Send_Test_Frame(test_sequence);
      USB_CDC_Report(test_sequence, tx_ok);
      ++test_sequence;
      last_can_test = now;
    }
#endif

    if (command_log_pending && USB_CDC_Print(pending_command_log))
      command_log_pending = false;

    if (w5500_ok && pc_peer_known && can_snapshot_dirty &&
        (uint32_t)(now - last_can_udp_tx) >= 100U)
    {
      uint8_t packet[C2E_CAN_SNAPSHOT_PACKET_SIZE];
      if (encode_can_snapshot(packet, &can_snapshot) &&
          W5500_SendUdp(packet, sizeof(packet), pc_peer_ip, 5001U))
      {
        can_snapshot_dirty = false;
      }
      last_can_udp_tx = now;
    }

    if (w5500_ok)
    {
      W5500_Poll();
      uint8_t payload[64];
      uint8_t source_ip[4];
      uint16_t payload_length = 0U;
      uint16_t source_port = 0U;
      if (W5500_ReceiveUdp(payload, sizeof(payload), &payload_length,
                           source_ip, &source_port))
      {
        memcpy(pc_peer_ip, source_ip, sizeof(pc_peer_ip));
        pc_peer_known = true;
        ModuleCommand decoded_commands[C2E_MODULE_COUNT];
        const bool command_packet = decode_commands(payload, payload_length,
                                                    decoded_commands);
        ++udp_rx_count;

        if (command_packet)
        {
          memcpy(received_commands, decoded_commands, sizeof(received_commands));
          can_command_next_module = 0U;
          can_command_pending = true;
          char command_line[128];
          int used = snprintf(command_line, sizeof(command_line), "CMD_RX");
          for (size_t i = 0U; i < C2E_MODULE_COUNT && used > 0 &&
                               used < (int)sizeof(command_line); ++i)
          {
            int n = snprintf(command_line + used,
                             sizeof(command_line) - (size_t)used,
                             " M%u=%u,%u,%u,%u,%u",
                             (unsigned int)(i + 1U),
                             received_commands[i].enable_power ? 1U : 0U,
                             (unsigned int)received_commands[i].pwm_servo_angle_deg,
                             (unsigned int)received_commands[i].sts_angle_deg,
                             received_commands[i].dc_dir ? 1U : 0U,
                             (unsigned int)received_commands[i].dc_duty_percent);
            if (n < 0 || n >= (int)(sizeof(command_line) - (size_t)used))
            {
              used = -1;
              break;
            }
            used += n;
          }
          if (used > 0 && used + 2 < (int)sizeof(command_line))
          {
            command_line[used++] = '\r';
            command_line[used++] = '\n';
            command_line[used] = '\0';
            memcpy(pending_command_log, command_line, (size_t)used + 1U);
            command_log_pending = true;
          }
        }
        (void)W5500_SendUdp(payload, payload_length, source_ip, source_port);
      }
    }

    if (w5500_ok)
    {
      HAL_GPIO_WritePin(LED2_GPIO_Port, LED2_Pin, GPIO_PIN_SET);
    }
    else if ((uint32_t)(now - last_w5500_led_toggle) >= W5500_ERROR_TOGGLE_MS)
    {
      HAL_GPIO_TogglePin(LED2_GPIO_Port, LED2_Pin);
      last_w5500_led_toggle = now;
    }

    if ((uint32_t)(now - last_status) >= 2000U)
    {
      char line[192];
      int length = snprintf(line, sizeof(line),
                            "SPI=%s W5500=%s VER=%02X PHY=%02X S0=%02X S1=%02X link=%s ping=%lu udp_rx=%lu can_cmd_tx=%lu\r\n",
                            W5500_SpiTransfersOk() ? "OK" : "ERR",
                            w5500_ok ? "OK" : "FAIL",
                            W5500_GetVersion(), W5500_GetPhyRegister(),
                            W5500_GetSocketStatus(), W5500_GetUdpSocketStatus(),
                            W5500_LinkIsUp() ? "up" : "down",
                            (unsigned long)W5500_GetPingCount(),
                            udp_rx_count,
                            (unsigned long)can_command_tx_queued);
      if ((length > 0) && ((size_t)length < sizeof(line))) USB_CDC_Print(line);
      last_status = now;
    }
    if ((uint32_t)(HAL_GetTick() - last_led_toggle) >= MCU_HEARTBEAT_TOGGLE_MS)
    {
      HAL_GPIO_TogglePin(LED1_GPIO_Port, LED1_Pin);
      last_led_toggle = HAL_GetTick();
    }
  }
}

static void LED_Init(void)
{
  GPIO_InitTypeDef gpio = {0};

  __HAL_RCC_GPIOB_CLK_ENABLE();
  HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin | LED2_Pin, GPIO_PIN_RESET);

  gpio.Pin = LED1_Pin | LED2_Pin;
  gpio.Mode = GPIO_MODE_OUTPUT_PP;
  gpio.Pull = GPIO_NOPULL;
  gpio.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(LED1_GPIO_Port, &gpio);
}

static void FDCAN1_Init(void)
{
  FDCAN_FilterTypeDef filter = {0};

  hfdcan1.Instance = FDCAN1;
  hfdcan1.Init.ClockDivider = FDCAN_CLOCK_DIV1;
  hfdcan1.Init.FrameFormat = FDCAN_FRAME_CLASSIC;
  hfdcan1.Init.Mode = FDCAN_MODE_NORMAL;
  /* Normal mode acknowledges valid received frames. */
  hfdcan1.Init.AutoRetransmission = ENABLE;
  hfdcan1.Init.TransmitPause = DISABLE;
  hfdcan1.Init.ProtocolException = DISABLE;

  /* FDCAN uses PCLK1 at 100 MHz: 100 MHz / (25 * 8 TQ) = 500 kbit/s,
   * 87.5% sample point. */
  hfdcan1.Init.NominalPrescaler = 25U;
  hfdcan1.Init.NominalSyncJumpWidth = 1U;
  hfdcan1.Init.NominalTimeSeg1 = 6U;
  hfdcan1.Init.NominalTimeSeg2 = 1U;

  /* Required by HAL although this application uses Classic CAN without BRS. */
  hfdcan1.Init.DataPrescaler = 25U;
  hfdcan1.Init.DataSyncJumpWidth = 1U;
  hfdcan1.Init.DataTimeSeg1 = 6U;
  hfdcan1.Init.DataTimeSeg2 = 1U;
  hfdcan1.Init.StdFiltersNbr = 1U;
  hfdcan1.Init.ExtFiltersNbr = 0U;
  hfdcan1.Init.TxFifoQueueMode = FDCAN_TX_FIFO_OPERATION;

  if (HAL_FDCAN_Init(&hfdcan1) != HAL_OK)
  {
    Error_Handler();
  }

  filter.IdType = FDCAN_STANDARD_ID;
  filter.FilterIndex = 0U;
  filter.FilterType = FDCAN_FILTER_MASK;
  filter.FilterConfig = FDCAN_FILTER_TO_RXFIFO0;
  /* A zero mask accepts every standard identifier. */
  filter.FilterID1 = 0U;
  filter.FilterID2 = 0U;
  if (HAL_FDCAN_ConfigFilter(&hfdcan1, &filter) != HAL_OK)
  {
    Error_Handler();
  }

  if (HAL_FDCAN_ConfigGlobalFilter(&hfdcan1,
                                   FDCAN_ACCEPT_IN_RX_FIFO0,
                                   FDCAN_ACCEPT_IN_RX_FIFO0,
                                   FDCAN_FILTER_REMOTE,
                                   FDCAN_FILTER_REMOTE) != HAL_OK)
  {
    Error_Handler();
  }

  if (HAL_FDCAN_Start(&hfdcan1) != HAL_OK)
  {
    Error_Handler();
  }
}

static void SPI1_Init(void)
{
  hspi1.Instance = SPI1;
  hspi1.Init.Mode = SPI_MODE_MASTER;
  hspi1.Init.Direction = SPI_DIRECTION_2LINES;
  hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi1.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi1.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi1.Init.NSS = SPI_NSS_SOFT;
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_8;
  hspi1.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi1.Init.CRCPolynomial = 7U;
  hspi1.Init.CRCLength = SPI_CRC_LENGTH_DATASIZE;
  hspi1.Init.NSSPMode = SPI_NSS_PULSE_DISABLE;
  if (HAL_SPI_Init(&hspi1) != HAL_OK) Error_Handler();
}

static void CAN_CommandTxPoll(void)
{
  if (!can_command_pending || HAL_FDCAN_GetTxFifoFreeLevel(&hfdcan1) == 0U)
    return;

  const uint8_t module = can_command_next_module;
  const ModuleCommand *command = &received_commands[module];
  uint8_t data[8] = {
    command->enable_power ? 1U : 0U,
    command->pwm_servo_angle_deg,
    (uint8_t)command->sts_angle_deg,
    (uint8_t)(command->sts_angle_deg >> 8),
    command->dc_dir ? 1U : 0U,
    command->dc_duty_percent,
    0U,
    0U
  };
  FDCAN_TxHeaderTypeDef header = {0};
  header.Identifier = C2E_COMMAND_CAN_ID_BASE + module;
  header.IdType = FDCAN_STANDARD_ID;
  header.TxFrameType = FDCAN_DATA_FRAME;
  header.DataLength = FDCAN_DLC_BYTES_6;
  header.ErrorStateIndicator = FDCAN_ESI_ACTIVE;
  header.BitRateSwitch = FDCAN_BRS_OFF;
  header.FDFormat = FDCAN_CLASSIC_CAN;
  header.TxEventFifoControl = FDCAN_NO_TX_EVENTS;
  header.MessageMarker = 0U;

  if (HAL_FDCAN_AddMessageToTxFifoQ(&hfdcan1, &header, data) != HAL_OK)
    return;

  ++can_command_tx_queued;
  ++can_command_next_module;
  if (can_command_next_module >= C2E_MODULE_COUNT)
  {
    can_command_pending = false;
    can_command_next_module = 0U;
  }
}

static uint8_t CAN_DlcToLength(uint32_t dlc)
{
  switch (dlc)
  {
    case FDCAN_DLC_BYTES_0: return 0U;
    case FDCAN_DLC_BYTES_1: return 1U;
    case FDCAN_DLC_BYTES_2: return 2U;
    case FDCAN_DLC_BYTES_3: return 3U;
    case FDCAN_DLC_BYTES_4: return 4U;
    case FDCAN_DLC_BYTES_5: return 5U;
    case FDCAN_DLC_BYTES_6: return 6U;
    case FDCAN_DLC_BYTES_7: return 7U;
    case FDCAN_DLC_BYTES_8: return 8U;
    default: return 0xffU;
  }
}

static void CAN_RxPoll(void)
{
  /* Drain a bounded number of frames per pass. */
  for (unsigned int count = 0U; count < 4U; ++count)
  {
    if (HAL_FDCAN_GetRxFifoFillLevel(&hfdcan1, FDCAN_RX_FIFO0) == 0U) break;
    FDCAN_RxHeaderTypeDef header = {0};
    uint8_t data[64] = {0};
    if (HAL_FDCAN_GetRxMessage(&hfdcan1, FDCAN_RX_FIFO0, &header, data) != HAL_OK) break;
    if (header.IdType != FDCAN_STANDARD_ID ||
        header.RxFrameType != FDCAN_DATA_FRAME ||
        header.FDFormat != FDCAN_CLASSIC_CAN ||
        header.Identifier < 0x101U || header.Identifier > 0x105U)
      continue;

    const uint8_t length = CAN_DlcToLength(header.DataLength);
    if (length > 8U) continue;
    const uint8_t slot = (uint8_t)(header.Identifier - 0x101U);
    can_snapshot.dlc[slot] = length;
    memset(can_snapshot.data[slot], 0xff, sizeof(can_snapshot.data[slot]));
    if (length != 0U) memcpy(can_snapshot.data[slot], data, length);
    can_snapshot_dirty = true;
    HAL_GPIO_TogglePin(LED2_GPIO_Port, LED2_Pin);
  }
}

#if C2E_TEST_ENABLED
static bool CAN_Send_Test_Frame(uint32_t sequence)
{
  FDCAN_TxHeaderTypeDef tx_header = {0};
  uint8_t tx_data[8] = {
    (uint8_t)(sequence >> 0),
    (uint8_t)(sequence >> 8),
    (uint8_t)(sequence >> 16),
    (uint8_t)(sequence >> 24),
    0xA5U, 0x5AU, 0xC3U, 0x3CU
  };
  uint32_t tx_buffer = 0U;
  uint32_t started_at;

  if (HAL_FDCAN_GetTxFifoFreeLevel(&hfdcan1) == 0U)
  {
    return false;
  }

  tx_header.Identifier = CAN_TEST_ID;
  tx_header.IdType = FDCAN_STANDARD_ID;
  tx_header.TxFrameType = FDCAN_DATA_FRAME;
  tx_header.DataLength = FDCAN_DLC_BYTES_8;
  tx_header.ErrorStateIndicator = FDCAN_ESI_ACTIVE;
  tx_header.BitRateSwitch = FDCAN_BRS_OFF;
  tx_header.FDFormat = FDCAN_CLASSIC_CAN;
  tx_header.TxEventFifoControl = FDCAN_NO_TX_EVENTS;
  tx_header.MessageMarker = 0U;

  if (HAL_FDCAN_AddMessageToTxFifoQ(&hfdcan1, &tx_header, tx_data) != HAL_OK)
  {
    return false;
  }
  tx_buffer = HAL_FDCAN_GetLatestTxFifoQRequestBuffer(&hfdcan1);
  started_at = HAL_GetTick();

  while ((uint32_t)(HAL_GetTick() - started_at) < CAN_TX_TIMEOUT_MS)
  {
    if (HAL_FDCAN_IsTxBufferMessagePending(&hfdcan1, tx_buffer) == 0U)
    {
      /* TXBTO is set only when the complete frame was transmitted. */
      return (READ_BIT(hfdcan1.Instance->TXBTO, tx_buffer) != 0U);
    }
  }

  if ((tx_buffer != 0U) && (HAL_FDCAN_IsTxBufferMessagePending(&hfdcan1, tx_buffer) != 0U))
  {
    (void)HAL_FDCAN_AbortTxRequest(&hfdcan1, tx_buffer);
  }
  return false;
}

static void USB_CDC_Report(uint32_t sequence, bool tx_ok)
{
  static char report[160];
  static bool banner_sent = false;
  int length;
  FDCAN_ProtocolStatusTypeDef status = {0};
  FDCAN_ErrorCountersTypeDef errors = {0};
  HAL_FDCAN_GetProtocolStatus(&hfdcan1, &status);
  HAL_FDCAN_GetErrorCounters(&hfdcan1, &errors);
  /* Recover even when no USB host is attached. */
  if (status.BusOff) CLEAR_BIT(hfdcan1.Instance->CCCR, FDCAN_CCCR_INIT);

  if (hUsbDeviceFS.dev_state != USBD_STATE_CONFIGURED)
  {
    banner_sent = false;
    return;
  }
  if (!banner_sent)
  {
    USB_CDC_Print("can2ethernet CAN TX: 500kbps ID=123 DLC=8 period=500ms\r\n");
    banner_sent = true;
    return;
  }
  length = snprintf(report, sizeof(report),
      "CAN_TX ID=123 SEQ=%lu %s TEC=%lu REC=%lu BO=%lu LEC=%lu\r\n",
      (unsigned long)sequence, tx_ok ? "ACK" : "NO_ACK",
      (unsigned long)errors.TxErrorCnt, (unsigned long)errors.RxErrorCnt,
      (unsigned long)status.BusOff, (unsigned long)status.LastErrorCode);
  if (length > 0 && length < (int)sizeof(report)) USB_CDC_Print(report);

}
#endif

static bool USB_CDC_Print(const char *message)
{
  static uint8_t tx_buffer[128];
  size_t length = strlen(message);
  if ((length == 0U) || (length >= sizeof(tx_buffer)) ||
      hUsbDeviceFS.dev_state != USBD_STATE_CONFIGURED) return false;
  USBD_CDC_HandleTypeDef *cdc = hUsbDeviceFS.pClassData;
  if (cdc == NULL || cdc->TxState != 0U) return false;
  memcpy(tx_buffer, message, length);
  return CDC_Transmit_FS(tx_buffer, (uint16_t)length) == USBD_OK;
}

void SystemClock_Config(void)
{
  RCC_OscInitTypeDef osc = {0};
  RCC_ClkInitTypeDef clk = {0};
  HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1);
  osc.OscillatorType = RCC_OSCILLATORTYPE_HSI | RCC_OSCILLATORTYPE_HSI48;
  osc.HSIState = RCC_HSI_ON;
  osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  osc.HSI48State = RCC_HSI48_ON;
  /* HSI16 / 4 * 50 / 2 = 100 MHz; TIM1 then divides by 4 for 25 MHz. */
  osc.PLL.PLLState = RCC_PLL_ON;
  osc.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  osc.PLL.PLLM = RCC_PLLM_DIV4;
  osc.PLL.PLLN = 50U;
  osc.PLL.PLLP = RCC_PLLP_DIV2;
  osc.PLL.PLLQ = RCC_PLLQ_DIV2;
  osc.PLL.PLLR = RCC_PLLR_DIV2;
  if (HAL_RCC_OscConfig(&osc) != HAL_OK) Error_Handler();
  clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
  clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  clk.AHBCLKDivider = RCC_SYSCLK_DIV1;
  clk.APB1CLKDivider = RCC_HCLK_DIV1;
  clk.APB2CLKDivider = RCC_HCLK_DIV1;
  if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_4) != HAL_OK) Error_Handler();
}

void Error_Handler(void)
{
  __disable_irq();
  HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin, GPIO_PIN_SET);
  for (;;) { }
}
