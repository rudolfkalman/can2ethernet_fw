#include "main.h"
#include "usb_device.h"
#include "usbd_cdc_if.h"
#include "w5500.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

/* CAN bring-up: send periodic classic frames and report status over USB CDC. */
#define CAN_TEST_ENABLED 1
#define CAN_RX_TEST_ENABLED 0
#define CAN_TX_TEST_ENABLED 1
#define CAN_TEST_ID 0x124U
#define CAN_TEST_PERIOD_MS 500U
#define CAN_TX_TIMEOUT_MS 100U
#define W5500_CS_TOGGLE_TEST 0
#define SPI_PATTERN_TEST 0
#define W5500_EXTCLK_TEST 0
#define MCU_HEARTBEAT_TOGGLE_MS 500U
#define W5500_ERROR_TOGGLE_MS 100U

DMA_HandleTypeDef hdma_adc1;
TIM_HandleTypeDef htim1;
#if CAN_TEST_ENABLED
FDCAN_HandleTypeDef hfdcan1;
#endif
SPI_HandleTypeDef hspi1;
extern USBD_HandleTypeDef hUsbDeviceFS;

void SystemClock_Config(void);
void Error_Handler(void);
static void LED_Init(void);
#if !CAN_TEST_ENABLED
static void SPI1_Init(void);
#if W5500_EXTCLK_TEST
static void W5500_ExtClock_Init(void);
#endif
#endif
#if CAN_TEST_ENABLED
static void FDCAN1_Init(void);
#if CAN_TX_TEST_ENABLED
static bool CAN_Send_Test_Frame(uint32_t sequence);
static void USB_CDC_Report(uint32_t sequence, bool tx_ok);
#endif
#if CAN_RX_TEST_ENABLED
static void CAN_RxPoll(void);
#endif
#endif
static bool USB_CDC_Print(const char *message);

int main(void)
{
  uint32_t last_led_toggle = 0U;
#if CAN_TX_TEST_ENABLED
  uint32_t last_test = 0U;
  uint32_t sequence = 0U;
#elif !CAN_TEST_ENABLED
  uint32_t last_status = 0U;
#endif
#if !CAN_TEST_ENABLED
#if SPI_PATTERN_TEST
  uint8_t pattern[64];
  uint8_t received[64];
  uint32_t spi_errors = 0U;
  for (size_t i = 0; i < sizeof(pattern); ++i)
    pattern[i] = (i & 1U) ? 0x55U : 0xAAU;
#else
  uint32_t last_w5500_led_toggle = 0U;
#if !W5500_CS_TOGGLE_TEST
  bool w5500_ok;
  uint32_t udp_rx_count = 0U;
#endif
#endif

#endif

  HAL_Init();
  SystemClock_Config();
  LED_Init();
  MX_USB_Device_Init();
#if !CAN_TEST_ENABLED
#if W5500_EXTCLK_TEST
  W5500_ExtClock_Init();
#endif
  SPI1_Init();
#if W5500_CS_TOGGLE_TEST || SPI_PATTERN_TEST
  {
    GPIO_InitTypeDef gpio = {0};
    __HAL_RCC_GPIOB_CLK_ENABLE();
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0, GPIO_PIN_SET); /* SCSn idle high */
    gpio.Pin = GPIO_PIN_0;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOB, &gpio);
  }
#else
  w5500_ok = W5500_Init();
#endif
#endif
#if CAN_TEST_ENABLED
  FDCAN1_Init();
#endif

#if !CAN_TEST_ENABLED || CAN_TX_TEST_ENABLED
  for (;;)
  {
    const uint32_t now = HAL_GetTick();
#else
  for (;;)
  {
#endif
#if !CAN_TEST_ENABLED
#if SPI_PATTERN_TEST
    /* CS stays high: exercise the master pins without issuing W5500 commands. */
    HAL_StatusTypeDef result = HAL_SPI_TransmitReceive(&hspi1, pattern, received,
                                                     sizeof(pattern), 100U);
    if (result != HAL_OK) ++spi_errors;
    if ((uint32_t)(now - last_status) >= 1000U)
    {
      char line[128];
      snprintf(line, sizeof(line),
               "SPI_PATTERN AA55 SCK=%luHz CS=HIGH HAL=%u errors=%lu\r\n",
               (unsigned long)(HAL_RCC_GetPCLK2Freq() / 256U),
               (unsigned int)result, (unsigned long)spi_errors);
      USB_CDC_Print(line);
      last_status = now;
    }
#elif W5500_CS_TOGGLE_TEST
    if ((uint32_t)(now - last_w5500_led_toggle) >= 500U)
    {
      HAL_GPIO_TogglePin(GPIOB, GPIO_PIN_0);
      last_w5500_led_toggle = now;
    }
    if ((uint32_t)(now - last_status) >= 2000U)
    {
      USB_CDC_Print("SCSn PB0 toggling at 1 Hz (500 ms high/low)\r\n");
      last_status = now;
    }
#else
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
        char printable[sizeof(payload) + 1U];
        for (uint16_t i = 0U; i < payload_length; ++i)
          printable[i] = (payload[i] >= 0x20U && payload[i] <= 0x7EU)
                            ? (char)payload[i] : '.';
        printable[payload_length] = '\0';
        char rx_line[160];
        int rx_length = snprintf(rx_line, sizeof(rx_line),
                                 "ETH_RX #%lu %u.%u.%u.%u:%u len=%u data=%s\r\n",
                                 (unsigned long)++udp_rx_count,
                                 source_ip[0], source_ip[1], source_ip[2], source_ip[3],
                                 source_port, payload_length, printable);
        if (rx_length > 0 && (size_t)rx_length < sizeof(rx_line))
          USB_CDC_Print(rx_line);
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
      char line[160];
      int length = snprintf(line, sizeof(line),
                            "SPI=%s W5500=%s VER=%02X PHY=%02X S0=%02X S1=%02X link=%s ping=%lu udp_rx=%lu\r\n",
                            W5500_SpiTransfersOk() ? "OK" : "ERR",
                            w5500_ok ? "OK" : "FAIL",
                            W5500_GetVersion(), W5500_GetPhyRegister(),
                            W5500_GetSocketStatus(), W5500_GetUdpSocketStatus(),
                            W5500_LinkIsUp() ? "up" : "down",
                            (unsigned long)W5500_GetPingCount(),
                            (unsigned long)udp_rx_count);
      if ((length > 0) && ((size_t)length < sizeof(line))) USB_CDC_Print(line);
      last_status = now;
    }
#endif

#endif
#if CAN_RX_TEST_ENABLED
    CAN_RxPoll();
#endif
#if CAN_TX_TEST_ENABLED
    if ((uint32_t)(now - last_test) >= CAN_TEST_PERIOD_MS)
    {
      const bool can_ok = CAN_Send_Test_Frame(sequence);
      HAL_GPIO_WritePin(LED2_GPIO_Port, LED2_Pin, can_ok ? GPIO_PIN_SET : GPIO_PIN_RESET);
      USB_CDC_Report(sequence, can_ok);
      sequence++;
      last_test = HAL_GetTick();
    }
#endif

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

#if !CAN_TEST_ENABLED && W5500_EXTCLK_TEST
static void W5500_ExtClock_Init(void)
{
  TIM_OC_InitTypeDef channel = {0};

  htim1.Instance = TIM1;
  htim1.Init.Prescaler = 0U;
  htim1.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim1.Init.Period = 3U; /* 100 MHz / (3 + 1) = 25 MHz */
  htim1.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim1.Init.RepetitionCounter = 0U;
  htim1.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_PWM_Init(&htim1) != HAL_OK) Error_Handler();

  channel.OCMode = TIM_OCMODE_PWM1;
  channel.Pulse = 2U; /* 50% duty */
  channel.OCPolarity = TIM_OCPOLARITY_HIGH;
  channel.OCFastMode = TIM_OCFAST_DISABLE;
  if (HAL_TIM_PWM_ConfigChannel(&htim1, &channel, TIM_CHANNEL_1) != HAL_OK)
    Error_Handler();

  HAL_TIM_MspPostInit(&htim1); /* PA8 = TIM1_CH1 */
  if (HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_1) != HAL_OK) Error_Handler();
}
#endif

#if CAN_TEST_ENABLED
static void FDCAN1_Init(void)
{
  FDCAN_FilterTypeDef filter = {0};

  hfdcan1.Instance = FDCAN1;
  hfdcan1.Init.ClockDivider = FDCAN_CLOCK_DIV1;
  hfdcan1.Init.FrameFormat = FDCAN_FRAME_CLASSIC;
  hfdcan1.Init.Mode = FDCAN_MODE_NORMAL;
  /* Keep retrying during the 100 ms test window so CANH/CANL is easy to probe. */
  hfdcan1.Init.AutoRetransmission = ENABLE;
  hfdcan1.Init.TransmitPause = DISABLE;
  hfdcan1.Init.ProtocolException = DISABLE;

  /* FDCAN uses PCLK1 at 100 MHz: 100 MHz / (25 * 8 TQ) = 500 kbit/s,
   * 87.5% sample point. */
  hfdcan1.Init.NominalPrescaler = 25U;
  hfdcan1.Init.NominalSyncJumpWidth = 1U;
  hfdcan1.Init.NominalTimeSeg1 = 6U;
  hfdcan1.Init.NominalTimeSeg2 = 1U;

  /* Required by HAL although this test sends Classic CAN without BRS. */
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
  filter.FilterID1 = CAN_TEST_ID;
  filter.FilterID2 = 0x7FFU;
  if (HAL_FDCAN_ConfigFilter(&hfdcan1, &filter) != HAL_OK)
  {
    Error_Handler();
  }

  if (HAL_FDCAN_ConfigGlobalFilter(&hfdcan1,
                                   FDCAN_REJECT,
                                   FDCAN_REJECT,
                                   FDCAN_REJECT_REMOTE,
                                   FDCAN_REJECT_REMOTE) != HAL_OK)
  {
    Error_Handler();
  }

  if (HAL_FDCAN_Start(&hfdcan1) != HAL_OK)
  {
    Error_Handler();
  }
}
#endif

#if !CAN_TEST_ENABLED
static void SPI1_Init(void)
{
  hspi1.Instance = SPI1;
  hspi1.Init.Mode = SPI_MODE_MASTER;
  hspi1.Init.Direction = SPI_DIRECTION_2LINES;
  hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi1.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi1.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi1.Init.NSS = SPI_NSS_SOFT;
#if SPI_PATTERN_TEST
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_256;
#else
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_8;
#endif
  hspi1.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi1.Init.CRCPolynomial = 7U;
  hspi1.Init.CRCLength = SPI_CRC_LENGTH_DATASIZE;
  hspi1.Init.NSSPMode = SPI_NSS_PULSE_DISABLE;
  if (HAL_SPI_Init(&hspi1) != HAL_OK) Error_Handler();
}

#endif
#if CAN_RX_TEST_ENABLED
static void CAN_RxPoll(void)
{
  static uint32_t frame_count;
  static bool banner_sent;
  static char rx_lines[8][128];
  static uint32_t rx_line_numbers[8];
  static uint8_t rx_write, rx_read;
  static uint32_t notify_frame;
  if (hUsbDeviceFS.dev_state != USBD_STATE_CONFIGURED)
  {
    banner_sent = false;
  }
  else if (!banner_sent)
  {
    USB_CDC_Print("can2ethernet CAN RX ready: 500kbps, ID=124, classic CAN\r\n");
    banner_sent = true;
  }

  /* Drain a bounded number of frames per pass, while still meeting LED timing. */
  for (unsigned int count = 0U; count < 4U; ++count)
  {
    if (HAL_FDCAN_GetRxFifoFillLevel(&hfdcan1, FDCAN_RX_FIFO0) == 0U) break;
    FDCAN_RxHeaderTypeDef header = {0};
    uint8_t data[64] = {0};
    if (HAL_FDCAN_GetRxMessage(&hfdcan1, FDCAN_RX_FIFO0, &header, data) != HAL_OK) break;
    ++frame_count;
    HAL_GPIO_TogglePin(LED2_GPIO_Port, LED2_Pin);
    const uint8_t length = (uint8_t)(header.DataLength & 0xFU);
    char line[128];
    int used = snprintf(line, sizeof(line), "CAN_RX #%lu ID=%03lX DLC=%u DATA=",
                        (unsigned long)frame_count,
                        (unsigned long)header.Identifier,
                        (unsigned int)length);
    if (length > 8U || used < 0 || used >= (int)sizeof(line)) continue;
    for (uint8_t i = 0U; i < length; ++i)
    {
      int n = snprintf(line + used, sizeof(line) - (size_t)used,
                       "%s%02X", i == 0U ? "" : " ", data[i]);
      if (n < 0 || n >= (int)(sizeof(line) - (size_t)used)) { used = -1; break; }
      used += n;
    }
    if (header.Identifier == CAN_TEST_ID && length == 8U && used > 0 && used < (int)sizeof(line))
    {
      uint32_t sequence = (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
                          ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
      int n = snprintf(line + used, sizeof(line) - (size_t)used,
                       " SEQ=%lu", (unsigned long)sequence);
      if (n < 0 || n >= (int)(sizeof(line) - (size_t)used)) used = -1;
      else used += n;
    }
    if (used > 0 && used + 2 < (int)sizeof(line))
    {
      line[used++] = '\r';
      line[used++] = '\n';
      line[used] = '\0';
      if ((uint8_t)(rx_write - rx_read) < 8U)
      {
        uint8_t slot = (uint8_t)(rx_write & 7U);
        memcpy(rx_lines[slot], line, (size_t)used + 1U);
        rx_line_numbers[slot] = frame_count;
        ++rx_write;
      }
    }
  }

  /* Confirm each frame only after its CAN_RX line is accepted by USB CDC. */
  if (notify_frame != 0U)
  {
    char line[48];
    (void)snprintf(line, sizeof(line), "SERIAL_OUT OK frame=%lu\r\n",
                   (unsigned long)notify_frame);
    if (USB_CDC_Print(line)) notify_frame = 0U;
  }
  else if (rx_read != rx_write)
  {
    uint8_t slot = (uint8_t)(rx_read & 7U);
    if (USB_CDC_Print(rx_lines[slot]))
    {
      notify_frame = rx_line_numbers[slot];
      ++rx_read;
    }
  }
}
#endif

#if CAN_TX_TEST_ENABLED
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
