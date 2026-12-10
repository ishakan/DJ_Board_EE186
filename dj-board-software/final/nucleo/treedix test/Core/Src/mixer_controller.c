#ifdef EE186_MIXER
#include "main.h"
#include "mixer_protocol.h"
#include <stdio.h>

enum { HALF_SAMPLES = 256, DMA_SAMPLES = HALF_SAMPLES * 2 };
#ifndef EE186_ONBOARD_DAC
static volatile uint16_t input[DMA_SAMPLES], output[DMA_SAMPLES];
#endif
static volatile unsigned received_blocks, relay_errors;
static UART_HandleTypeDef link;
static MixParser parser;

static void configure_pins(GPIO_TypeDef *port, uint32_t pins, uint32_t af, uint32_t pull)
{
    GPIO_InitTypeDef cfg = {
        .Pin = pins, .Mode = GPIO_MODE_AF_PP, .Pull = pull,
        .Speed = GPIO_SPEED_FREQ_VERY_HIGH, .Alternate = af
    };
    HAL_GPIO_Init(port, &cfg);
}

static void start_link(void)
{
    __HAL_RCC_USART3_CLK_ENABLE();
    configure_pins(GPIOD, GPIO_PIN_8 | GPIO_PIN_9, GPIO_AF7_USART3, GPIO_PULLUP);
    link.Instance = USART3;
    link.Init.BaudRate = 115200;
    link.Init.WordLength = UART_WORDLENGTH_8B;
    link.Init.StopBits = UART_STOPBITS_1;
    link.Init.Parity = UART_PARITY_NONE;
    link.Init.Mode = UART_MODE_TX_RX;
    link.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    link.Init.OverSampling = UART_OVERSAMPLING_16;
    link.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
    link.Init.ClockPrescaler = UART_PRESCALER_DIV1;
    if (HAL_UART_Init(&link) != HAL_OK) Error_Handler();
}

#ifndef EE186_ONBOARD_DAC
static void configure_dma(DMA_Channel_TypeDef *channel, SAI_Block_TypeDef *sai,
                          volatile uint16_t *samples, uint32_t options)
{
    channel->CPAR = (uint32_t)&sai->DR;
    channel->CMAR = (uint32_t)samples;
    channel->CNDTR = DMA_SAMPLES;
    channel->CCR = DMA_CCR_PSIZE_0 | DMA_CCR_MSIZE_0 | DMA_CCR_MINC |
                   DMA_CCR_CIRC | DMA_CCR_PL_1 | options;
}

#endif

static void start_audio(void)
{
    __HAL_RCC_HSI_ENABLE();
    const uint32_t start = HAL_GetTick();
    while (!__HAL_RCC_GET_FLAG(RCC_FLAG_HSIRDY))
        if (HAL_GetTick() - start > 100) Error_Handler();
    __HAL_RCC_SAI1_CONFIG(RCC_SAI1CLKSOURCE_HSI);
    __HAL_RCC_SAI1_CLK_ENABLE();
#ifndef EE186_ONBOARD_DAC
    __HAL_RCC_DMA1_CLK_ENABLE();
    __HAL_RCC_DMAMUX1_CLK_ENABLE();
#endif
    configure_pins(GPIOE, GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_6,
                   GPIO_AF13_SAI1, GPIO_PULLDOWN);
#ifndef EE186_ONBOARD_DAC
    configure_pins(GPIOE, GPIO_PIN_3, GPIO_AF13_SAI1, GPIO_NOPULL);

#endif

    // Two 16-bit Philips I2S slots, WS low for left, one-clock WS lead.
    const uint32_t frame = 31 | (15U << SAI_xFRCR_FSALL_Pos) |
                           SAI_xFRCR_FSDEF | SAI_xFRCR_FSOFF;
    const uint32_t slots = SAI_xSLOTR_SLOTSZ_0 |
                           (1U << SAI_xSLOTR_NBSLOT_Pos) |
                           (3U << SAI_xSLOTR_SLOTEN_Pos);
    SAI1_Block_A->FRCR = frame;
    SAI1_Block_A->SLOTR = slots;
#ifdef EE186_ONBOARD_DAC
    GPIO_InitTypeDef pins = {.Pin = GPIO_PIN_4 | GPIO_PIN_5,
                             .Mode = GPIO_MODE_ANALOG, .Pull = GPIO_NOPULL};
    HAL_GPIO_Init(GPIOA, &pins);
    __HAL_RCC_DAC1_CLK_ENABLE();
    DAC1->MCR = 0;  // Buffered outputs on both external pins.
    DAC1->DHR12RD = 0x08000800U;
    DAC1->CR = DAC_CR_EN1 | DAC_CR_EN2;

    // Two words (one stereo frame) reach one quarter of the eight-word FIFO.
    SAI1_Block_A->CR1 = SAI_xCR1_MODE_0 | SAI_xCR1_MODE_1 |
                        SAI_xCR1_DS_2 | SAI_xCR1_CKSTR;
    SAI1_Block_A->CR2 = SAI_xCR2_FFLUSH | SAI_xCR2_FTH_0;
    SAI1_Block_A->IMR = SAI_xIMR_FREQIE | SAI_xIMR_OVRUDRIE;
    HAL_NVIC_SetPriority(SAI1_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(SAI1_IRQn);
#else
    SAI1_Block_B->FRCR = frame;
    SAI1_Block_B->SLOTR = slots;
    SAI1_Block_A->CR1 = SAI_xCR1_MODE_0 | SAI_xCR1_MODE_1 |
                        SAI_xCR1_DS_2 | SAI_xCR1_CKSTR | SAI_xCR1_DMAEN;
    SAI1_Block_B->CR1 = SAI_xCR1_MODE_1 | SAI_xCR1_SYNCEN_0 |
                        SAI_xCR1_DS_2 | SAI_xCR1_CKSTR | SAI_xCR1_DMAEN;
    // RX requests on the first word. TX refills from the empty threshold.
    SAI1_Block_A->CR2 = SAI_xCR2_FFLUSH;
    SAI1_Block_B->CR2 = SAI_xCR2_FFLUSH;
    DMAMUX1_Channel0->CCR = DMA_REQUEST_SAI1_A;
    DMAMUX1_Channel1->CCR = DMA_REQUEST_SAI1_B;
    configure_dma(DMA1_Channel1, SAI1_Block_A, input,
                  DMA_CCR_HTIE | DMA_CCR_TCIE | DMA_CCR_TEIE);
    configure_dma(DMA1_Channel2, SAI1_Block_B, output, DMA_CCR_DIR);
    HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);
    DMA1_Channel2->CCR |= DMA_CCR_EN;
    DMA1_Channel1->CCR |= DMA_CCR_EN;
    const uint32_t fifo_start = HAL_GetTick();
    while (!(SAI1_Block_B->SR & SAI_xSR_FLVL))
        if (HAL_GetTick() - fifo_start > 100) Error_Handler();
    SAI1_Block_B->CR1 |= SAI_xCR1_SAIEN;
#endif
    SAI1_Block_A->CR1 |= SAI_xCR1_SAIEN;
}

#ifdef EE186_ONBOARD_DAC
static inline uint32_t dac_code(uint16_t pcm)
{
    // Leave headroom at the analog output for loud tracks. Round the
    // offset-binary sample to half-scale around the DAC midpoint.
    const uint32_t offset = pcm ^ 0x8000U;
    return 1024U + ((offset + 16U) >> 5);
}

void SAI1_IRQHandler(void)
{
    static unsigned frames;
    const uint32_t status = SAI1_Block_A->SR;
    if (status & SAI_xSR_OVRUDR) {
        ++relay_errors;
        SAI1_Block_A->CR1 &= ~SAI_xCR1_SAIEN;
        while (SAI1_Block_A->CR1 & SAI_xCR1_SAIEN) {}
        SAI1_Block_A->CR2 |= SAI_xCR2_FFLUSH;
        SAI1_Block_A->CLRFR = SAI_xCLRFR_COVRUDR;
        SAI1_Block_A->CR1 |= SAI_xCR1_SAIEN;
        return;
    }
    if (status & SAI_xSR_FREQ) {
        const uint16_t left = (uint16_t)SAI1_Block_A->DR;
        const uint16_t right = (uint16_t)SAI1_Block_A->DR;
        DAC1->DHR12RD = dac_code(left) | (dac_code(right) << 16);
        if (++frames == HALF_SAMPLES / 2) {
            ++received_blocks;
            frames = 0;
        }
    }
}
#else
void DMA1_Channel1_IRQHandler(void)
{
    const uint32_t flags = DMA1->ISR;
    DMA1->IFCR = DMA_IFCR_CGIF1;
    const uint32_t completed = flags & (DMA_ISR_HTIF1 | DMA_ISR_TCIF1);
    if ((flags & DMA_ISR_TEIF1) ||
        (completed != DMA_ISR_HTIF1 && completed != DMA_ISR_TCIF1)) {
        ++relay_errors;
        return;
    }
    ++received_blocks;

    // TX usually prefetches slightly ahead of RX. Wait for the TX half to
    // finish before writing it, with a bounded wait even if audio clocks stop.
    const unsigned offset = completed == DMA_ISR_HTIF1 ? 0 : HALF_SAMPLES;
    const uint32_t start = SysTick->VAL;
    const uint32_t budget = SystemCoreClock / 8000;
    for (;;) {
        unsigned remaining = DMA1_Channel2->CNDTR;
        if ((offset == 0 && remaining <= HALF_SAMPLES && remaining > HALF_SAMPLES / 2) ||
            (offset != 0 && remaining > HALF_SAMPLES + HALF_SAMPLES / 2))
            break;
        const uint32_t now = SysTick->VAL;
        const uint32_t elapsed = start >= now ? start - now : start + SysTick->LOAD + 1 - now;
        if (elapsed >= budget) {
            ++relay_errors;
            return;
        }
    }
    for (unsigned i = offset; i < offset + HALF_SAMPLES; ++i)
        output[i] = input[i];
    if ((SAI1_Block_A->SR | SAI1_Block_B->SR) & SAI_xSR_OVRUDR) {
        SAI1_Block_A->CLRFR = SAI_xCLRFR_COVRUDR;
        SAI1_Block_B->CLRFR = SAI_xCLRFR_COVRUDR;
        ++relay_errors;
    }
}

#endif

static void request(uint8_t command, uint8_t deck, uint8_t value,
                    uint8_t *raw_reply)
{
    static uint8_t sequence;

    static const char *const replies[] = {
        "OK", "invalid command", "SD mount failed",
        "missing or unsupported WAV", "SD/file read error",
        "deck empty", "paused", "playing", "end of track",
        "deck buffer underrun", "missing or unsupported FLAC",
        "Daisy PG9 stayed low", "Daisy PG9 stayed high",
        "Daisy PG9 toggled", "SPI setup or speed change failed",
        "card did not enter SPI idle (CMD0)",
        "card interface check failed (CMD8)",
        "card initialization failed (CMD55/ACMD41)",
        "card addressing setup failed", "card sector read failed",
        "no supported filesystem found",
        "SD driver registration failed"
    };

    uint8_t packet[MIX_PACKET_SIZE];
    ++sequence;

    mix_packet(packet, command, sequence, deck, value);

    if (HAL_UART_Transmit(&link, packet, sizeof(packet), 20) != HAL_OK) {
        puts("Daisy link transmit failed");
        return;
    }

    const uint32_t start = HAL_GetTick();

    while (HAL_GetTick() - start < 3000) {
        uint8_t byte;

        if (HAL_UART_Receive(&link, &byte, 1, 10) == HAL_OK &&
            mix_feed(&parser, byte) &&
            parser.data[1] == MIX_REPLY &&
            parser.data[2] == sequence &&
            parser.data[3] == deck) {

            uint8_t code = parser.data[4];

            if (raw_reply != 0) {
                *raw_reply = code;
            } else {
                printf("%c %s\r\n", 'A' + deck,
                    code < sizeof(replies) / sizeof(replies[0])
                    ? replies[code] : "unknown result");
            }

            return;
        }
    }

    puts("Daisy reply timed out");
}

static void handle_line(char *line)
{
    static const struct { const char *name; uint8_t id; } commands[] = {
        {"load", MIX_LOAD}, {"play", MIX_PLAY}, {"pause", MIX_PAUSE},
        {"cue", MIX_CUE}, {"gain", MIX_GAIN}, {"status", MIX_STATUS},
        {"fade", MIX_FADE}, {"tone", MIX_TONE}
    };
    if (!strcmp(line, "diag")) {
    uint8_t sector[4] = {0};
    uint8_t cmd_response = 0;
    uint8_t data_token = 0;
    uint8_t transfer_ok = 0;

    uint8_t hal_status = 0;
    uint8_t hal_error_lo = 0;
    uint8_t hal_error_hi = 0;

    for (unsigned i = 0; i < 4; ++i)
        request(MIX_DIAG, 0, i, &sector[i]);

    request(MIX_DIAG, 0, 4, &cmd_response);
    request(MIX_DIAG, 0, 5, &data_token);
    request(MIX_DIAG, 0, 6, &transfer_ok);

    request(MIX_DIAG, 0, 7, &hal_status);
    request(MIX_DIAG, 0, 8, &hal_error_lo);
    request(MIX_DIAG, 0, 9, &hal_error_hi);

    uint32_t failed_sector =
        (uint32_t)sector[0] |
        ((uint32_t)sector[1] << 8) |
        ((uint32_t)sector[2] << 16) |
        ((uint32_t)sector[3] << 24);

    uint16_t hal_error =
        (uint16_t)hal_error_lo |
        ((uint16_t)hal_error_hi << 8);

    printf("SD diagnostics:\r\n");

    printf("Failed sector: %lu\r\n",
           (unsigned long)failed_sector);

    printf("SD command response: 0x%02X\r\n", cmd_response);
    printf("Data token: 0x%02X\r\n", data_token);

    printf("SPI transfer: %s\r\n",
           transfer_ok ? "OK" : "FAILED");

    printf("HAL status: %u\r\n", hal_status);
    printf("HAL error: 0x%04X\r\n", hal_error);

    return;
}
    if (!strcmp(line, "sourcews")) {
        request(MIX_SOURCE_WS, 0, 0, 0);
        return;
    }
    if (!strcmp(line, "pins")) {
        // Sample the live alternate-function inputs without changing pin modes.
        uint32_t previous = GPIOE->IDR;
        uint32_t toggled = 0;
        const uint32_t start = HAL_GetTick();
        while (HAL_GetTick() - start < 10) {
            uint32_t now = GPIOE->IDR;
            toggled |= now ^ previous;
            previous = now;
        }
        printf("Clock activity: BCLK %u, WS %u, DATA %u; SAI SR 0x%lx\r\n",
               !!(toggled & GPIO_PIN_5), !!(toggled & GPIO_PIN_4),
               !!(toggled & GPIO_PIN_6), (unsigned long)SAI1_Block_A->SR);
        return;
    }
    if (!strcmp(line, "audio")) {
        printf("RX blocks %u, relay errors %u\r\n", received_blocks, relay_errors);
        return;
    }
    char *name = strtok(line, " \t");
    if (!name) return;
    for (unsigned i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i) {
        if (strcmp(name, commands[i].name)) continue;
        const uint8_t id = commands[i].id;
        unsigned deck = 0, value = 0;
        if (id != MIX_FADE && id != MIX_TONE) {
            const char *arg = strtok(NULL, " \t");
            if (!arg || arg[1] || (*arg != 'a' && *arg != 'b')) break;
            deck = *arg - 'a';
        }
        const int selects_track = id == MIX_LOAD || id == MIX_PLAY || id == MIX_CUE;
        const char *arg = strtok(NULL, " \t");
        if (id == MIX_GAIN || id == MIX_FADE || id == MIX_TONE || (selects_track && arg)) {
            if (!arg || strlen(arg) > 3 || strspn(arg, "0123456789") != strlen(arg)) break;
            for (; *arg; ++arg) value = value * 10 + (*arg - '0');
            const unsigned limit = selects_track ? UINT8_MAX : (id == MIX_TONE ? 1U : 100U);
            if (value > limit || (selects_track && value == 0)) break;
        } else if (arg) {
            break;
        }
        if (strtok(NULL, " \t")) break;
        request(id, deck, value, 0);
        return;
    }
    puts("load/play/cue a|b [1..255], pause/status a|b, gain a|b 0..100, fade 0..100, tone 0|1, audio, pins, sourcews, diag");
}

void MixerController(UART_HandleTypeDef *console)
{
    start_link();
    start_audio();
    puts("EE186 mixer console. Enter help for commands.");
    char line[48];
    unsigned count = 0;
    int overflow = 0;
    for (;;) {
        uint8_t byte;
        if (HAL_UART_Receive(console, &byte, 1, 20) != HAL_OK) continue;
        if (byte == '\r' || byte == '\n') {
            if (overflow) puts("Command too long");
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
}
#endif
