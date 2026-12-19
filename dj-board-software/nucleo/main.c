/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Starts the Nucleo and hands control to the selected application.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include "mixer_panel.h"
#include "mixer_protocol.h"
#include <stdbool.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
enum { SYNC_A, SYNC_B, CUE_A, CUE_B, PLAY_PAUSE_A, PLAY_PAUSE_B, BUTTON_COUNT };
enum { FADER_A = 6, CROSSFADER, FADER_B, POT_COUNT };
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
UART_HandleTypeDef hlpuart1;

/* USER CODE BEGIN PV */
static ADC_HandleTypeDef hadc1;

// Audio output state.
static DAC_HandleTypeDef hdac1;

// USART3 carries control requests and replies between the Nucleo and Daisy.
static UART_HandleTypeDef link;
static MixParser parser;
static uint8_t sequence, control_sequence; // Last sequence sent and sequence of the pending control.
static PanelRequest control_request;
static uint32_t control_sent;               // Tick when the pending request was sent.
static bool control_pending;

// Map each physical button to the command and deck it controls.
static const struct {
    GPIO_TypeDef *port;
    uint16_t pin;
    uint8_t command, deck;
    bool uses_exti;
} button_inputs[BUTTON_COUNT] = {
    [SYNC_A]       = {(GPIO_TypeDef *)0x48001400, 0x0002, MIX_TEMPO_SYNC, 0, true},  // PF1, CN9 pin 19
    [SYNC_B]       = {(GPIO_TypeDef *)0x48000C00, 0x0040, MIX_TEMPO_SYNC, 1, true},  // PD6, CN9 pin 4
    [CUE_A]        = {(GPIO_TypeDef *)0x48000C00, 0x0080, MIX_REWIND, 0, true},      // PD7, CN9 pin 2
    [CUE_B]        = {(GPIO_TypeDef *)0x48001400, 0x0080, MIX_REWIND, 1, false},     // PF7, CN9 pin 26. Cue A uses EXTI7.
    [PLAY_PAUSE_A] = {(GPIO_TypeDef *)0x48001000, 0x0004, MIX_PLAY_PAUSE, 0, true},  // PE2, CN9 pin 14 (D56)
    [PLAY_PAUSE_B] = {(GPIO_TypeDef *)0x48001400, 0x0100, MIX_PLAY_PAUSE, 1, true},  // PF8, CN9 pin 24 (D61)
};
static struct {
    bool raw, stable;
    uint32_t changed_at;
} buttons[BUTTON_COUNT];
static volatile unsigned button_edges, pressed_at_edge; // One bit per button, updated by EXTI.
static unsigned pending_buttons;                         // Debounced presses waiting for a request.

// EQ inputs are listed in A0 through A5 order, followed by the faders.
static const struct {
    uint32_t channel;
    uint8_t command, deck;
} pot_inputs[POT_COUNT] = {
    {ADC_CHANNEL_8,  MIX_LOW,  1},  // A0, PA3: B low
    {ADC_CHANNEL_1,  MIX_LOW,  0},  // A1, PC0: A low
    {ADC_CHANNEL_4,  MIX_HIGH, 0},  // A2, PC3: A high
    {ADC_CHANNEL_2,  MIX_MID,  1},  // A3, PC1: B mid
    {ADC_CHANNEL_13, MIX_MID,  0},  // A4, PC4: A mid
    {ADC_CHANNEL_14, MIX_HIGH, 1},  // A5, PC5: B high
    [FADER_A]    = {ADC_CHANNEL_6,  MIX_GAIN, 0},  // CN10 pin 11, PA1
    [CROSSFADER] = {ADC_CHANNEL_3,  MIX_FADE, 0},  // CN10 pin 9, PC2
    [FADER_B]    = {ADC_CHANNEL_16, MIX_GAIN, 1},  // CN10 pin 7, PB1
};
static struct {
    uint8_t level, sent;
    bool ready;
} pots[POT_COUNT];
static bool adc_ready;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_LPUART1_UART_Init(void);
/* USER CODE BEGIN PFP */
static bool MX_ADC1_Init(void);
static void MX_USART3_UART_Init(void);
static void MixerButtonsInit(void);
static void MX_SAI1_Init(void);
static void MixerControllerInit(UART_HandleTypeDef *console, bool pots_ready);
static void handle_line(char *line);
static void print_reply(int code);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* Serial console output ----------------------------------------------------*/

/* __io_putchar() sends one character from printf() through the Mac serial port. */
int __io_putchar(int ch)
{
  uint8_t byte = (uint8_t)ch;
  return HAL_UART_Transmit(&hlpuart1, &byte, 1, 100) == HAL_OK ? byte : EOF;
}

/* HAL calls this when the serial console is deinitialized. */
void HAL_UART_MspDeInit(UART_HandleTypeDef *huart)
{
  if (huart->Instance == (USART_TypeDef *)0x40008000)
  {
    __HAL_RCC_LPUART1_CLK_DISABLE();
    HAL_GPIO_DeInit((GPIO_TypeDef *)0x48001800, 0x0180); // PG7 and PG8
  }
}

/* Potentiometer readings ---------------------------------------------------*/

/* ReadPotentiometer() selects one ADC channel and returns its raw reading. */
static bool ReadPotentiometer(uint32_t channel, uint32_t *value)
{
  ADC_ChannelConfTypeDef config = {0};
  config.Channel = channel;
  config.Rank = ADC_REGULAR_RANK_1;
  config.SamplingTime = ADC_SAMPLETIME_247CYCLES_5;
  config.SingleDiff = ADC_SINGLE_ENDED;
  config.OffsetNumber = ADC_OFFSET_NONE;
  if (HAL_ADC_ConfigChannel(&hadc1, &config) != HAL_OK ||
      HAL_ADC_Start(&hadc1) != HAL_OK)
  {
    return false;
  }

  // Limit the wait to 1 ms so the mixer can keep servicing the other controls.
  bool converted = HAL_ADC_PollForConversion(&hadc1, 1) == HAL_OK;
  if (converted)
  {
    *value = HAL_ADC_GetValue(&hadc1);
  }
  HAL_ADC_Stop(&hadc1);
  return converted;
}

/* sample_pot() reads one knob or slider. */
static void sample_pot(uint32_t now)
{
    static uint32_t last_sample;
    static unsigned next;

    // Read one input every 2 ms. All nine inputs take at least 18 ms.
    if (!adc_ready || now - last_sample < 2)
    {
        return;
    }
    last_sample = now;

    // Move to the next input and wrap back to the first after the last one.
    const unsigned index = next;
    next = (next + 1) % POT_COUNT;
    uint32_t raw;
    if (!ReadPotentiometer(pot_inputs[index].channel, &raw))
    {
        return;
    }

    // Convert this 12-bit reading directly to the nearest percentage.
    const uint8_t level = (raw * 100 + 2047) / 4095;
    // Reverse Deck A because its slider voltage falls as volume is raised.
    pots[index].level = index == FADER_A ? 100 - level : level;
    pots[index].ready = true;
}

/* pot_request() prepares the next knob or fader update for the Daisy. */
static bool pot_request(uint32_t now, PanelRequest *request)
{
    static uint32_t last_sent;
    static unsigned next;
    // One update per 20 ms caps knob and fader traffic at 50 requests per second.
    if (now - last_sent < 20) return false;
    for (unsigned offset = 0; offset < POT_COUNT; ++offset) {
        const unsigned index = (next + offset) % POT_COUNT;
        if (!pots[index].ready || pots[index].level == pots[index].sent)
        {
            continue;
        }
        *request = (PanelRequest){pot_inputs[index].command, pot_inputs[index].deck,
                                  pots[index].level, 120};
        last_sent = now;
        next = (index + 1) % POT_COUNT;
        return true;
    }
    return false;
}

/* Button interrupts and debouncing -----------------------------------------*/

/* button_pressed() reads an active-low button. */
static bool button_pressed(unsigned index)
{
    return HAL_GPIO_ReadPin(button_inputs[index].port, button_inputs[index].pin) == GPIO_PIN_RESET;
}

/* clears the EXTI flag from the interrupt and saves the pin level for the main loop. */
static void record_button_edge(unsigned index)
{
    const uint16_t pin_of_button = button_inputs[index].pin;
    if (__HAL_GPIO_EXTI_GET_IT(pin_of_button) == 0) {
    	return;
    }
    // Without this the pending bit stays set and the handler re-enters forever.
    __HAL_GPIO_EXTI_CLEAR_IT(pin_of_button);

    const unsigned val = (unsigned)1 << index;

    // reads whether the button is actually pressed
    bool is_pressed = HAL_GPIO_ReadPin(button_inputs[index].port, button_inputs[index].pin) == GPIO_PIN_RESET;

    if (is_pressed) {
    	pressed_at_edge |= val;
    } else {
    	pressed_at_edge &= ~ val;
    }

    button_edges |= val;
}


/* EXTI1_IRQHandler() handles Deck A tempo sync on PF1. */
void EXTI1_IRQHandler(void)
{
    record_button_edge(SYNC_A);
}

/* EXTI2_IRQHandler() handles Deck A play/pause on PE2. */
void EXTI2_IRQHandler(void)
{
    record_button_edge(PLAY_PAUSE_A);
}

/* EXTI9_5_IRQHandler() checks the three buttons that share this interrupt vector. */
void EXTI9_5_IRQHandler(void)
{
    record_button_edge(SYNC_B);
    record_button_edge(CUE_A);
    record_button_edge(PLAY_PAUSE_B);
}

/* service_buttons() confirms presses from EXTI and polls Cue B. */
static void service_buttons(uint32_t now)
{
    unsigned edges = 0, pressed_edges = 0;
    if (button_edges) {
        // Copy and clear the saved events together so EXTI cannot update them halfway through.
        const uint32_t primask = __get_PRIMASK();
        __disable_irq();
        edges = button_edges;
        pressed_edges = pressed_at_edge;
        button_edges = 0;
        __set_PRIMASK(primask);
    }
    for (unsigned i = 0; i < BUTTON_COUNT; ++i) {
        const unsigned bit = (unsigned)1 << i;
        const bool edge = (edges & bit) != 0;
        if (button_inputs[i].uses_exti && !edge && buttons[i].raw == buttons[i].stable) continue;
        const bool pressed = edge ? (pressed_edges & bit) != 0 : button_pressed(i);
        if (edge || pressed != buttons[i].raw) {
            buttons[i].raw = pressed;
            buttons[i].changed_at = now;
        }

        // Require 25 ms of stable input to filter out switch bounce.
        if (pressed != buttons[i].stable && now - buttons[i].changed_at >= 25) {
            buttons[i].stable = pressed;
            if (pressed) pending_buttons |= bit;
        }
    }
}

/* button_request() fills in the command for the next confirmed press. */
static bool button_request(PanelRequest *request)
{
    for (unsigned i = 0; i < BUTTON_COUNT; ++i) {
        if (!(pending_buttons & ((unsigned)1 << i))) continue;
        pending_buttons &= ~((unsigned)1 << i);
        const uint8_t command = button_inputs[i].command;
        // Allow 3 seconds for cue and sync to refill from SD and 300 ms for the other button commands.
        *request = (PanelRequest){command, button_inputs[i].deck, 0,
                                  command == MIX_REWIND || command == MIX_TEMPO_SYNC ? 3000 : 300};
        return true;
    }
    return false;
}

/* Audio interrupt handlers -------------------------------------------------*/

/* dac_code() scales signed 16-bit PCM for the onboard 12-bit DAC. */
static inline uint32_t dac_code(uint16_t pcm)
{
    // Flip the sign bit, then round and divide by 32 to get a value from 0 to 2048.
    // Adding 1024 centers silence at 2048 and leaves room at both ends of the DAC range.
    const uint32_t offset = pcm ^ 0x8000;
    return 1024 + ((offset + 16) >> 5);
}

/* SAI1_IRQHandler() plays one stereo frame through the two onboard DAC channels. */
void SAI1_IRQHandler(void)
{
    SAI_Block_TypeDef *const receiver = (SAI_Block_TypeDef *)0x40015404;
    const uint32_t status = receiver->SR;
    if (status & SAI_xSR_OVRUDR) {
        // Restart reception with an empty FIFO after an overrun.
        receiver->CR1 &= ~SAI_xCR1_SAIEN;
        while (receiver->CR1 & SAI_xCR1_SAIEN) {}
        receiver->CR2 |= SAI_xCR2_FFLUSH;
        receiver->CLRFR = SAI_xCLRFR_COVRUDR;
        receiver->CR1 |= SAI_xCR1_SAIEN;
        return;
    }
    if (status & SAI_xSR_FREQ) {
        const uint16_t left = (uint16_t)receiver->DR;
        const uint16_t right = (uint16_t)receiver->DR;
        ((DAC_TypeDef *)0x40007400)->DHR12RD = dac_code(left) | (dac_code(right) << 16);
    }
}

/* Daisy UART and console commands ------------------------------------------*/

/* send_request() sends a seven-byte packet with a sequence number and CRC. */
static bool send_request(uint8_t command, uint8_t deck, uint8_t value)
{
    uint8_t packet[MIX_PACKET_SIZE];
    mix_packet(packet, command, ++sequence, deck, value);
    return HAL_UART_Transmit(&link, packet, sizeof(packet), 20) == HAL_OK;
}

//DONE
/* print_reply() displays the result in the serial terminal. */
static void print_reply(int code)
{
    // Play/Pause replies with the new deck state.
    const bool processed = (code == MIX_OK || code == MIX_PLAYING || code == MIX_PAUSED);
    if (processed) {
        printf("%s\r\n", "OK");
    } else {
        printf("%s\r\n", "Failed");
    }
}

/* control_reply() handles a reply for a knob, button, or OLED request. */
static void control_reply(int reply)
{
    const uint8_t command = control_request.command;
    if (command == MIX_GAIN || command == MIX_FADE ||
        (command >= MIX_LOW && command <= MIX_HIGH)) {
        // Avoid repeating the same unsupported command on older Daisy firmware.
        if (reply == MIX_OK || reply == MIX_BAD_COMMAND) {
            for (unsigned i = 0; i < POT_COUNT; ++i) {
                if (pot_inputs[i].command == command && pot_inputs[i].deck == control_request.deck) {
                    pots[i].sent = control_request.value;
                    break;
                }
            }
        }
    } else if (command == MIX_TEMPO_SYNC || command == MIX_REWIND || command == MIX_PLAY_PAUSE) {
        print_reply(reply);
    } else {
        MixerPanelReply(&control_request, reply);
    }
}

/* feed_reply() reads one byte of a reply and checks which request it belongs to. */
static bool feed_reply(uint8_t byte)
{
    if (!mix_feed(&parser, byte) || parser.data[MIX_OFFSET_COMMAND] != MIX_REPLY) return false;
    if (control_pending && parser.data[MIX_OFFSET_SEQUENCE] == control_sequence &&
        parser.data[MIX_OFFSET_DECK] == control_request.deck) {
        control_pending = false;
        control_reply(parser.data[MIX_OFFSET_VALUE]);
        return false;
    }
    return true;
}

/* request_load() asks the Daisy to load a track and waits for its reply. */
static void request_load(uint8_t deck, uint8_t track)
{
    if (!send_request(MIX_LOAD, deck, track)) {
        print_reply(MIX_IO_ERROR);
        return;
    }
    const uint8_t request_sequence = sequence;
    const uint32_t start = HAL_GetTick();

    // Allow up to 3 seconds to open the file and prefill the deck buffer.
    while (HAL_GetTick() - start < 3000) {
        uint8_t byte;

        if (HAL_UART_Receive(&link, &byte, 1, 10) == HAL_OK &&
            feed_reply(byte) &&
            parser.data[MIX_OFFSET_SEQUENCE] == request_sequence &&
            parser.data[MIX_OFFSET_DECK] == deck) {
            print_reply(parser.data[MIX_OFFSET_VALUE]);
            return;
        }
    }

    print_reply(MIX_IO_ERROR);
}

//DONE
/* handle_line() accepts load followed by a deck letter and a digit from 0 to 5. */
static void handle_line(char *line)
{
    // storing the command type, deck referenced, and the track number
    // requested from user input in the serial monitor.
    const char *command = strtok(line, " \t");
    if (!command) return;

    const char *deck = strtok(NULL, " \t");
    const char *track = strtok(NULL, " \t");

    // checking to make sure that the command syntax is correct, the deck referenced is available,
    // and that the track requested is within the available list
    if (strcmp(command, "load") != 0 ||
        !deck || deck[1] != '\0' || (deck[0] != 'a' && deck[0] != 'b') ||
        !track || track[1] != '\0' || track[0] < '0' || track[0] > '5' ||
        strtok(NULL, " \t")) {
        print_reply(MIX_BAD_COMMAND);
        return;
    }

    // Convert the two input characters to the deck index and track number.
    request_load(deck[0] - 'a', track[0] - '0');
}

/* Main loop control updates ------------------------------------------------*/


/* USER CODE END 0 */

/**
  * @brief  Start the board and run the mixer.
  * @retval int
  */
int main(void)
{
  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Initialize the HAL and start its system tick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize the board pins and serial console */
  MX_GPIO_Init();
  MX_LPUART1_UART_Init();
  /* USER CODE BEGIN 2 */

  // Start the mixer inputs, audio link, and front panel.
  bool pots_ready = MX_ADC1_Init();
  MX_USART3_UART_Init();
  MixerButtonsInit();
  MX_SAI1_Init();
  MixerControllerInit(&hlpuart1, pots_ready);
  MixerPanelInit();

  puts("EE186 serial terminal.");
  char line[48]; // Store up to 47 characters and the terminating zero.
  unsigned count = 0;
  int overflow = 0;

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */

	uint8_t byte;
	while (HAL_UART_Receive(&link, &byte, 1, 0) == HAL_OK)
		feed_reply(byte);
	const uint32_t now = HAL_GetTick();
	if (control_pending && now - control_sent >= control_request.timeout_ms) {
		control_pending = false;
		control_reply(-1);
	}
	service_buttons(now);
	sample_pot(now);
	MixerPanelDisplay(now);
	// Send one request at a time, starting with any confirmed button press.
	if (!control_pending && (button_request(&control_request) ||
							 MixerPanelRequest(now, &control_request) ||
							 pot_request(now, &control_request))) {
		if (send_request(control_request.command, control_request.deck, control_request.value)) {
			control_sequence = sequence;
			control_sent = now;
			control_pending = true;
		} else {
			control_reply(-1);
		}
	}
//    service_controls();

    // Try one byte without waiting so the other controls can keep running.
    if (HAL_UART_Receive(&hlpuart1, &byte, 1, 0) != HAL_OK) continue;

    // Enter submits the line. Backspace and Delete remove the last character.
    if (byte == '\r' || byte == '\n') {
      if (overflow) print_reply(MIX_BAD_COMMAND);
      else if (count) {
        line[count] = '\0';
        handle_line(line);
      }
      count = 0;
      overflow = 0;
    } else if (byte == 8 || byte == 127) {
      if (count) --count;
    } else if (byte >= 32 && byte < 127) {
      if (count < sizeof(line) - 1) line[count++] = (char)byte;
      else overflow = 1;
    }
  }
  /* USER CODE END 3 */
}

/**
  * @brief Set the CPU and bus clocks for the mixer.
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_MSI;
  RCC_OscInitStruct.MSIState = RCC_MSI_ON;
  RCC_OscInitStruct.MSICalibrationValue = 0;
  RCC_OscInitStruct.MSIClockRange = RCC_MSIRANGE_6;
  // The mixer clock is 4 MHz / 1 * 40 / 2 = 80 MHz.
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_MSI;
  RCC_OscInitStruct.PLL.PLLM = 1;
  RCC_OscInitStruct.PLL.PLLN = 40;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV2;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV7;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  const uint32_t flash_latency = FLASH_LATENCY_4;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, flash_latency) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief Set up the Mac serial console at 115200 baud, 8N1.
  * @param None
  * @retval None
  */
static void MX_LPUART1_UART_Init(void)
{

  /* USER CODE BEGIN LPUART1_Init 0 */
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  /* Use APB1 as the serial console clock. */
  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_LPUART1;
  PeriphClkInit.Lpuart1ClockSelection = RCC_LPUART1CLKSOURCE_PCLK1;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
  {
    Error_Handler();
  }
  __HAL_RCC_LPUART1_CLK_ENABLE();

  /* PG7 is LPUART1_TX and PG8 is LPUART1_RX. */
  __HAL_RCC_GPIOG_CLK_ENABLE();
  GPIO_InitStruct.Pin = 0x0180;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  GPIO_InitStruct.Alternate = GPIO_AF8_LPUART1;
  HAL_GPIO_Init((GPIO_TypeDef *)0x48001800, &GPIO_InitStruct);
  /* USER CODE END LPUART1_Init 0 */

  /* USER CODE BEGIN LPUART1_Init 1 */

  /* USER CODE END LPUART1_Init 1 */
  hlpuart1.Instance = (USART_TypeDef *)0x40008000;
  hlpuart1.Init.BaudRate = 115200;
  hlpuart1.Init.WordLength = UART_WORDLENGTH_8B;
  hlpuart1.Init.StopBits = UART_STOPBITS_1;
  hlpuart1.Init.Parity = UART_PARITY_NONE;
  hlpuart1.Init.Mode = UART_MODE_TX_RX;
  hlpuart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  hlpuart1.Init.ClockPrescaler = UART_PRESCALER_DIV1;
  hlpuart1.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&hlpuart1) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_SetTxFifoThreshold(&hlpuart1, UART_TXFIFO_THRESHOLD_1_8) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_SetRxFifoThreshold(&hlpuart1, UART_RXFIFO_THRESHOLD_1_8) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_DisableFifoMode(&hlpuart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN LPUART1_Init 2 */

  /* USER CODE END LPUART1_Init 2 */

}

/**
  * @brief Configure the board's starting pin modes.
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */
  // The mixer sets the final audio, button, and display pin modes during its own setup.
  GPIO_TypeDef *const port_a = (GPIO_TypeDef *)0x48000000;
  GPIO_TypeDef *const port_b = (GPIO_TypeDef *)0x48000400;
  GPIO_TypeDef *const port_c = (GPIO_TypeDef *)0x48000800;
  GPIO_TypeDef *const port_d = (GPIO_TypeDef *)0x48000C00;
  GPIO_TypeDef *const port_e = (GPIO_TypeDef *)0x48001000;
  GPIO_TypeDef *const port_f = (GPIO_TypeDef *)0x48001400;
  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOE_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOF_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOG_CLK_ENABLE();
  HAL_PWREx_EnableVddIO2();

  /*Configure GPIO pins : PE2 PE3 */
  GPIO_InitStruct.Pin = 0x000C;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF13_SAI1;
  HAL_GPIO_Init(port_e, &GPIO_InitStruct);

  /*Configure GPIO pins : PF0 PF1 PF2 */
  GPIO_InitStruct.Pin = 0x0007;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_OD;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  GPIO_InitStruct.Alternate = GPIO_AF4_I2C2;
  HAL_GPIO_Init(port_f, &GPIO_InitStruct);

  /*Configure GPIO pin : PF7 */
  GPIO_InitStruct.Pin = 0x0080;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF13_SAI1;
  HAL_GPIO_Init(port_f, &GPIO_InitStruct);

  /*Configure GPIO pins : PC0 PC1 PC2 PC3
                           PC4 PC5 */
  GPIO_InitStruct.Pin = 0x003F;
  GPIO_InitStruct.Mode = GPIO_MODE_ANALOG_ADC_CONTROL;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(port_c, &GPIO_InitStruct);

  /*Configure GPIO pins : PA0 PA1 */
  GPIO_InitStruct.Pin = 0x0003;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLDOWN;
  HAL_GPIO_Init(port_a, &GPIO_InitStruct);

  /*Configure GPIO pin : PA3 */
  GPIO_InitStruct.Pin = 0x0008;
  GPIO_InitStruct.Mode = GPIO_MODE_ANALOG_ADC_CONTROL;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(port_a, &GPIO_InitStruct);

  /*Configure GPIO pins : PA4 PA5 PA6 PA7 */
  GPIO_InitStruct.Pin = 0x00F0;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  GPIO_InitStruct.Alternate = GPIO_AF5_SPI1;
  HAL_GPIO_Init(port_a, &GPIO_InitStruct);

  /*Configure GPIO pin : PB0 */
  GPIO_InitStruct.Pin = 0x0001;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF2_TIM3;
  HAL_GPIO_Init(port_b, &GPIO_InitStruct);

  /*Configure GPIO pin : PB1 */
  GPIO_InitStruct.Pin = 0x0002;
  GPIO_InitStruct.Mode = GPIO_MODE_ANALOG_ADC_CONTROL;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(port_b, &GPIO_InitStruct);

  /*Configure GPIO pins : PB2 PB6 */
  GPIO_InitStruct.Pin = 0x0044;
  GPIO_InitStruct.Mode = GPIO_MODE_ANALOG;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(port_b, &GPIO_InitStruct);

  /*Configure GPIO pins : PE7 PE8 PE9 PE10
                           PE11 PE12 PE13 */
  GPIO_InitStruct.Pin = 0x3F80;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF1_TIM1;
  HAL_GPIO_Init(port_e, &GPIO_InitStruct);

  /*Configure GPIO pins : PE14 PE15 */
  GPIO_InitStruct.Pin = 0xC000;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF3_TIM1_COMP1;
  HAL_GPIO_Init(port_e, &GPIO_InitStruct);

  /*Configure GPIO pin : PB10 */
  GPIO_InitStruct.Pin = 0x0400;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF1_TIM2;
  HAL_GPIO_Init(port_b, &GPIO_InitStruct);

  /*Configure GPIO pins : PB12 PB13 PB15 */
  GPIO_InitStruct.Pin = 0xB000;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF13_SAI2;
  HAL_GPIO_Init(port_b, &GPIO_InitStruct);

  /*Configure GPIO pin : PB14 */
  GPIO_InitStruct.Pin = 0x4000;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF14_TIM15;
  HAL_GPIO_Init(port_b, &GPIO_InitStruct);

  /*Configure GPIO pins : PD14 PD15 */
  GPIO_InitStruct.Pin = 0xC000;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF2_TIM4;
  HAL_GPIO_Init(port_d, &GPIO_InitStruct);

  /*Configure GPIO pin : PC6 */
  GPIO_InitStruct.Pin = 0x0040;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF13_SAI2;
  HAL_GPIO_Init(port_c, &GPIO_InitStruct);

  /*Configure GPIO pin : PC7 */
  GPIO_InitStruct.Pin = 0x0080;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF2_TIM3;
  HAL_GPIO_Init(port_c, &GPIO_InitStruct);

  /*Configure GPIO pins : PC8 PC9 PC10 PC11
                           PC12 */
  GPIO_InitStruct.Pin = 0x1F00;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  GPIO_InitStruct.Alternate = GPIO_AF12_SDMMC1;
  HAL_GPIO_Init(port_c, &GPIO_InitStruct);

  /*Configure GPIO pins : PA8 PA10 */
  GPIO_InitStruct.Pin = 0x0500;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  GPIO_InitStruct.Alternate = GPIO_AF10_OTG_FS;
  HAL_GPIO_Init(port_a, &GPIO_InitStruct);

  /*Configure GPIO pin : PA9 */
  GPIO_InitStruct.Pin = 0x0200;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(port_a, &GPIO_InitStruct);

  /*Configure GPIO pin : PD0 */
  GPIO_InitStruct.Pin = 0x0001;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  GPIO_InitStruct.Alternate = GPIO_AF9_CAN1;
  HAL_GPIO_Init(port_d, &GPIO_InitStruct);

  /*Configure GPIO pin : PD2 */
  GPIO_InitStruct.Pin = 0x0004;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  GPIO_InitStruct.Alternate = GPIO_AF12_SDMMC1;
  HAL_GPIO_Init(port_d, &GPIO_InitStruct);

  /*Configure GPIO pins : PD3 PD4 PD5 PD6 */
  GPIO_InitStruct.Pin = 0x0078;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  GPIO_InitStruct.Alternate = GPIO_AF7_USART2;
  HAL_GPIO_Init(port_d, &GPIO_InitStruct);

  /*Configure GPIO pins : PB3 PB4 PB5 */
  GPIO_InitStruct.Pin = 0x0038;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  GPIO_InitStruct.Alternate = GPIO_AF6_SPI3;
  HAL_GPIO_Init(port_b, &GPIO_InitStruct);

  /*Configure GPIO pins : PB8 PB9 */
  GPIO_InitStruct.Pin = 0x0300;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_OD;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  GPIO_InitStruct.Alternate = GPIO_AF4_I2C1;
  HAL_GPIO_Init(port_b, &GPIO_InitStruct);

  /*Configure GPIO pin : PE0 */
  GPIO_InitStruct.Pin = 0x0001;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF2_TIM4;
  HAL_GPIO_Init(port_e, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* Mixer peripheral setup ---------------------------------------------------*/

/**
  * @brief Configure ADC1 for one 12-bit potentiometer reading at a time.
  * @retval true if ADC initialization and calibration succeeded.
  */
static bool MX_ADC1_Init(void)
{
  // A8 (PA1) starts as a digital input and is used for the Deck A fader.
  GPIO_InitTypeDef pin = {0};
  pin.Pin = 0x0002;
  pin.Mode = GPIO_MODE_ANALOG_ADC_CONTROL;
  pin.Pull = GPIO_NOPULL;
  HAL_GPIO_Init((GPIO_TypeDef *)0x48000000, &pin);

  /* ADC1 parameter configuration */
  __HAL_RCC_ADC_CLK_ENABLE();
  hadc1.Instance = (ADC_TypeDef *)0x50040000;
  hadc1.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4;
  hadc1.Init.Resolution = ADC_RESOLUTION_12B;
  hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
  hadc1.Init.ScanConvMode = ADC_SCAN_DISABLE;
  hadc1.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
  hadc1.Init.NbrOfConversion = 1;
  hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
  hadc1.Init.Overrun = ADC_OVR_DATA_PRESERVED;
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
  {
    return false;
  }
  return HAL_ADCEx_Calibration_Start(&hadc1, ADC_SINGLE_ENDED) == HAL_OK;
}

/**
  * @brief Configure USART3 as the 115200-baud 8N1 link to the Daisy.
  * @retval None
  */
static void MX_USART3_UART_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStruct = {0};

    __HAL_RCC_USART3_CLK_ENABLE();

    /* PD8 is USART3_TX and PD9 is USART3_RX. */
    GPIO_InitStruct.Pin = 0x0300;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull = GPIO_PULLUP;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    GPIO_InitStruct.Alternate = GPIO_AF7_USART3;
    HAL_GPIO_Init((GPIO_TypeDef *)0x48000C00, &GPIO_InitStruct);

    /* USART3 parameter configuration */
    link.Instance = (USART_TypeDef *)0x40004800;
    link.Init.BaudRate = 115200;
    link.Init.WordLength = UART_WORDLENGTH_8B;
    link.Init.StopBits = UART_STOPBITS_1;
    link.Init.Parity = UART_PARITY_NONE;
    link.Init.Mode = UART_MODE_TX_RX;
    link.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    link.Init.OverSampling = UART_OVERSAMPLING_16;
    link.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
    link.Init.ClockPrescaler = UART_PRESCALER_DIV1;
    // Buffer a complete Daisy reply while the foreground updates the panel or ADC.
    if (HAL_UART_Init(&link) != HAL_OK ||
        HAL_UARTEx_EnableFifoMode(&link) != HAL_OK)
        Error_Handler();
}

/**
  * @brief Configure the deck button GPIO and enable their EXTI interrupts.
  * @retval None
  */
static void MixerButtonsInit(void)
{
    GPIO_InitTypeDef pins = {.Pull = GPIO_PULLUP};
    uint16_t interrupt_pins = 0;
    // Cue B uses a plain input because Cue A is already routed to EXTI7.
    for (unsigned i = 0; i < BUTTON_COUNT; ++i) {
        pins.Pin = button_inputs[i].pin;
        pins.Mode = button_inputs[i].uses_exti ? GPIO_MODE_IT_RISING_FALLING : GPIO_MODE_INPUT;
        HAL_GPIO_Init(button_inputs[i].port, &pins);
        if (button_inputs[i].uses_exti) interrupt_pins |= pins.Pin;
        buttons[i].raw = buttons[i].stable = button_pressed(i);
    }
    __HAL_GPIO_EXTI_CLEAR_IT(interrupt_pins);
    // Keep the button interrupts below audio and OLED transfers in priority.
    HAL_NVIC_SetPriority(EXTI1_IRQn, 4, 0);
    HAL_NVIC_SetPriority(EXTI2_IRQn, 4, 0);
    HAL_NVIC_SetPriority(EXTI9_5_IRQn, 4, 0);
    HAL_NVIC_EnableIRQ(EXTI1_IRQn);
    HAL_NVIC_EnableIRQ(EXTI2_IRQn);
    HAL_NVIC_EnableIRQ(EXTI9_5_IRQn);
}

/**
  * @brief Configure both onboard DAC channels and start their outputs at silence.
  * @retval None
  */
static void MX_DAC1_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStruct = {0};
    DAC_ChannelConfTypeDef config = {0};

    /* PA4 is the left DAC output and PA5 is the right DAC output. */
    GPIO_InitStruct.Pin = 0x0030;
    GPIO_InitStruct.Mode = GPIO_MODE_ANALOG;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    HAL_GPIO_Init((GPIO_TypeDef *)0x48000000, &GPIO_InitStruct);
    __HAL_RCC_DAC1_CLK_ENABLE();

    hdac1.Instance = (DAC_TypeDef *)0x40007400;
    if (HAL_DAC_Init(&hdac1) != HAL_OK) Error_Handler();

    config.DAC_SampleAndHold = DAC_SAMPLEANDHOLD_DISABLE;
    // Each received I2S frame supplies the next stereo pair to the DAC.
    config.DAC_Trigger = DAC_TRIGGER_NONE;
    config.DAC_HighFrequency = DAC_HIGH_FREQUENCY_INTERFACE_MODE_DISABLE;
    config.DAC_OutputBuffer = DAC_OUTPUTBUFFER_ENABLE;
    config.DAC_ConnectOnChipPeripheral = DAC_CHIPCONNECT_DISABLE;
    config.DAC_UserTrimming = DAC_TRIMMING_FACTORY;
    if (HAL_DAC_ConfigChannel(&hdac1, &config, DAC_CHANNEL_1) != HAL_OK ||
        HAL_DAC_ConfigChannel(&hdac1, &config, DAC_CHANNEL_2) != HAL_OK)
        Error_Handler();

    // The midpoint of the 12-bit range is the code for silence on each channel.
    if (HAL_DACEx_DualSetValue(&hdac1, DAC_ALIGN_12B_R, 2048, 2048) != HAL_OK ||
        HAL_DAC_Start(&hdac1, DAC_CHANNEL_1) != HAL_OK ||
        HAL_DAC_Start(&hdac1, DAC_CHANNEL_2) != HAL_OK)
        Error_Handler();
}

/**
  * @brief Configure SAI1 to receive I2S from the Daisy and start the audio output.
  * @retval None
  */
static void MX_SAI1_Init(void)
{
    SAI_Block_TypeDef *const receiver = (SAI_Block_TypeDef *)0x40015404;
    GPIO_InitTypeDef GPIO_InitStruct = {0};

    __HAL_RCC_HSI_ENABLE();
    const uint32_t start = HAL_GetTick();
    while (!__HAL_RCC_GET_FLAG(RCC_FLAG_HSIRDY))
        if (HAL_GetTick() - start > 100) Error_Handler();
    __HAL_RCC_SAI1_CONFIG(RCC_SAI1CLKSOURCE_HSI);
    __HAL_RCC_SAI1_CLK_ENABLE();

    /* PE4, PE5, and PE6 carry the I2S word clock, bit clock, and data from the Daisy. */
    GPIO_InitStruct.Pin = 0x0070;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull = GPIO_PULLDOWN;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    GPIO_InitStruct.Alternate = GPIO_AF13_SAI1;
    HAL_GPIO_Init((GPIO_TypeDef *)0x48001000, &GPIO_InitStruct);

    // Two 16-bit I2S slots make 32 bits per frame. FRL and FSALL store 32 - 1 and 16 - 1.
    // WS is low for left and changes one bit clock before the sample begins.
    const uint32_t frame = 31 | (15 << SAI_xFRCR_FSALL_Pos) |
                           SAI_xFRCR_FSDEF | SAI_xFRCR_FSOFF;
    const uint32_t slots = SAI_xSLOTR_SLOTSZ_0 |
                           (1 << SAI_xSLOTR_NBSLOT_Pos) |
                           (3 << SAI_xSLOTR_SLOTEN_Pos);
    receiver->FRCR = frame;
    receiver->SLOTR = slots;
    MX_DAC1_Init();

    // Two words (one stereo frame) reach one quarter of the eight-word FIFO.
    receiver->CR1 = SAI_xCR1_MODE_0 | SAI_xCR1_MODE_1 |
                        SAI_xCR1_DS_2 | SAI_xCR1_CKSTR;
    receiver->CR2 = SAI_xCR2_FFLUSH | SAI_xCR2_FTH_0;
    receiver->IMR = SAI_xIMR_FREQIE | SAI_xIMR_OVRUDRIE;
    HAL_NVIC_SetPriority(SAI1_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(SAI1_IRQn);
    receiver->CR1 |= SAI_xCR1_SAIEN;
}

/* MixerControllerInit() records ADC readiness and enables the serial console FIFO. */
static void MixerControllerInit(UART_HandleTypeDef *console, bool pots_ready)
{
    adc_ready = pots_ready;
    for (unsigned i = 0; i < POT_COUNT; ++i) pots[i].sent = UINT8_MAX;
    (void)HAL_UARTEx_EnableFifoMode(console);
}

/* USER CODE END 4 */

/**
  * @brief  Stop execution after a setup error.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* Disable interrupts and stop here so a debugger can inspect the failure. */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Provide a reporting hook for failed HAL parameter checks.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
