/**
 * @file mixer_panel.c
 * This file contains the code to read the rotary encoder and draw the DJ mixer display on the OLED screen.
 */
#include "main.h"
#include "mixer_panel.h"
#include "mixer_protocol.h"
#include <stdio.h>

// the OLED is 128 by 128 pixels; a 120-pixel waveform fits 24 bars at 5 pixels per step.
enum { WIDTH = 128, HEIGHT = 128, PEAKS = 24, PRESS = 1, HOLD = 2 };
enum { SCAN, CATALOG_PAGES, CATALOG_READY, CATALOG_FAILED };
enum { DISPLAY_IDLE, DISPLAY_WINDOW, DISPLAY_PIXELS };

static I2C_HandleTypeDef oled;
static DMA_HandleTypeDef oled_tx;
static uint16_t address;
// two 4-bit pixels fit in each byte. 128 * 128 / 2 = 8192 pixel bytes plus one I2C control byte.
// SSD1327 display RAM stores two 4-bit grayscale pixels per byte.
// from: https://files.waveshare.com/upload/a/ac/SSD1327-datasheet.pdf
static uint8_t frame[1 + WIDTH * HEIGHT / 2];
// SSD1327 commands: 0x00 = command control byte, 0x75 = row range, 0x15 = column range.
// each column address represents two pixels; rows 0-127 and columns 0-63 cover the screen.
// from: https://files.waveshare.com/upload/a/ac/SSD1327-datasheet.pdf
static uint8_t window[] = {0x00, 0x75, 0, HEIGHT - 1, 0x15, 0, WIDTH / 2 - 1};
static bool enabled, dirty;
static uint8_t display_transfer;
static uint32_t last_frame;

static volatile bool encoder_ready;
static volatile int16_t encoder_steps;
static volatile uint8_t encoder_action;
static uint8_t previous_ab, button_raw, button_stable;
static int8_t encoder_count;
static uint32_t button_changed, button_pressed;

static uint8_t tracks[255], count, selected, first_visible, page, catalog;
static uint8_t poll_field;
static uint32_t last_poll;
static const char *message;
static struct {
    uint8_t state, track, peaks[PEAKS];
} decks[2];

static const char font_chars[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ:/- .";
/* 5x7 font characters */
static const uint8_t font_rows[][7] = {
    {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31},
    {30,1,1,14,1,1,30}, {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30},
    {14,16,16,30,17,17,14}, {31,1,2,4,8,8,8}, {14,17,17,14,17,17,14},
    {14,17,17,15,1,1,14}, {14,17,17,31,17,17,17}, {30,17,17,30,17,17,30},
    {14,17,16,16,16,17,14}, {30,17,17,17,17,17,30}, {31,16,16,30,16,16,31},
    {31,16,16,30,16,16,16}, {14,17,16,23,17,17,15}, {17,17,17,31,17,17,17},
    {14,4,4,4,4,4,14}, {7,2,2,2,18,18,12}, {17,18,20,24,20,18,17},
    {16,16,16,16,16,16,31}, {17,27,21,21,17,17,17}, {17,25,25,21,19,19,17},
    {14,17,17,17,17,17,14}, {30,17,17,30,16,16,16}, {14,17,17,17,21,18,13},
    {30,17,17,30,20,18,17}, {15,16,16,14,1,1,30}, {31,4,4,4,4,4,4},
    {17,17,17,17,17,17,14}, {17,17,17,17,17,10,4}, {17,17,17,21,21,21,10},
    {17,17,10,4,10,17,17}, {17,17,10,4,4,4,4}, {31,1,2,4,8,16,31},
    {0,4,4,0,4,4,0}, {1,2,2,4,8,8,16}, {0,0,0,31,0,0,0},
    {0,0,0,0,0,0,0}, {0,0,0,0,0,12,12},
};

// pixel(): sets one pixel's brightness in the packed display buffer
static void pixel(int x, int y, uint8_t shade) {
    uint8_t *packed = &frame[1 + y * (WIDTH / 2) + x / 2];
    if (x & 1) {
        *packed = (*packed & 0xf0) | shade;
    } else {
        *packed = (*packed & 0x0f) | (shade << 4);
    }
}

// rect(): fills a rectangle of pixels at the requested brightness
static void rect(int x, int y, int width, int height, uint8_t shade) {
    for (int row = y; row < y + height; ++row) {
        for (int col = x; col < x + width; ++col) {
            pixel(col, row, shade);
        }
    }
}

// text(): draws a label with the stored 5-by-7 font and one pixel between letters
static void text(int x, int y, const char *label, uint8_t shade) {
    for (; *label && x <= WIDTH - 5; x += 6, ++label) {
        const char *glyph = strchr(font_chars, *label);
        if (!glyph) {
            continue;
        }
        const uint8_t *rows = font_rows[glyph - font_chars];
        for (int row = 0; row < 7; ++row) {
            for (int col = 0; col < 5; ++col) {
                if (rows[row] & (16U >> col)) {
                    pixel(x + col, y + row, shade);
                }
            }
        }
    }
}

// draw_deck(): draws one deck's track, playback state, and recent audio levels
static void draw_deck(unsigned deck, int top) {
    const uint8_t state = decks[deck].state;
    const char *state_text;
    if (state == MIX_PLAYING) {
        state_text = "PLAY";
    } else if (state == MIX_PAUSED) {
        state_text = "PAUSE";
    } else if (state == MIX_ENDED) {
        state_text = "END";
    } else if (state == MIX_IO_ERROR) {
        state_text = "SD ERROR";
    } else {
        state_text = "EMPTY";
    }
    char label[18];
    snprintf(label, sizeof(label), "%c %s", 'A' + deck, state_text);
    text(4, top + 1, label, 15);
    if (state != MIX_EMPTY) {
        if (decks[deck].track) {
            snprintf(label, sizeof(label), "TRACK %03u", (unsigned)decks[deck].track);
        } else {
            snprintf(label, sizeof(label), "DECK%c", 'A' + deck);
        }
        text(69, top + 1, label, 12);
    }
    const int center = top + 24;
    rect(4, center, 120, 1, 3);
    for (int bar = 0; bar < PEAKS; ++bar) {
        const int height = decks[deck].peaks[bar] * 11 / 15;
        if (height) {
            rect(4 + bar * 5, center - height, 3, height * 2 + 1, 12);
        }
    }
    rect(124, center - 11, 1, 23, 15);
    rect(0, top + 39, WIDTH, 1, 4);
}

// draw_panel(): draws both decks and the part of the track list that fits on the screen
static void draw_panel(void) {
    // SSD1327 I2C control byte 0x40 indicates display data rather than commands.
    // from: https://files.waveshare.com/upload/a/ac/SSD1327-datasheet.pdf
    frame[0] = 0x40;
    memset(frame + 1, 0, sizeof(frame) - 1);
    draw_deck(0, 0);
    draw_deck(1, 40);

    if (message) {
        text(4, 82, message, 12);
    } else {
        text(4, 82, "SONGS", 12);
    }
    if (!count) {
        return;
    }
    if (selected < first_visible) {
        first_visible = selected;
    }
    if (selected >= (unsigned)first_visible + 3) {
        first_visible = selected - 2;
    }
    for (unsigned row = 0; row < 3 && first_visible + row < count; ++row) {
        const unsigned index = first_visible + row;
        const int y = 94 + row * 11;
        char label[12];
        snprintf(label, sizeof(label), "TRACK %03u", (unsigned)tracks[index]);
        if (index == selected) {
            rect(2, y - 1, 124, 10, 15);
            text(4, y, label, 0);
        } else {
            text(4, y, label, 10);
        }
    }
}

// oled_command(): sends one OLED command over I2C, with a parameter when needed
static bool oled_command(uint8_t command, uint8_t value, bool parameter) {
    // SSD1327 I2C control byte 0x00 selects the command stream.
    // from: https://files.waveshare.com/upload/a/ac/SSD1327-datasheet.pdf
    uint8_t bytes[] = {0x00, command, value};
    uint16_t length;
    if (parameter) {
        length = 3;
    } else {
        length = 2;
    }
    return HAL_I2C_Master_Transmit(&oled, address, bytes, length, 20) == HAL_OK;
}

// MX_I2C1_Init(): sets up I2C1 with the timing from the original 16 MHz OLED example
static bool MX_I2C1_Init(void) {
    // select HSI as the I2C1 kernel clock and enable the peripheral clock (RCC).
    // from: https://www.st.com/resource/en/reference_manual/rm0432-stm32l4-series-system-memory-power-control-stmicroelectronics.pdf
    __HAL_RCC_I2C1_CONFIG(RCC_I2C1CLKSOURCE_HSI);
    __HAL_RCC_I2C1_CLK_ENABLE();
    oled.Instance = I2C1;
    // I2C_TIMINGR fields: PRESC, SCLDEL, SDADEL, SCLH and SCLL configure bus timing.
    // the exact value is retained from the original 16 MHz course example.
    // from: https://www.st.com/resource/en/reference_manual/rm0432-stm32l4-series-system-memory-power-control-stmicroelectronics.pdf
    oled.Init.Timing = 0x00300617;
    oled.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
    return HAL_I2C_Init(&oled) == HAL_OK;
}

// MX_I2C1_DMA_Init(): sets up DMA for OLED transfers with lower interrupt priority than audio
static bool MX_I2C1_DMA_Init(void) {
    // DMA/DMAMUX route the I2C1 TX request to a memory-to-peripheral DMA channel.
    // from: https://www.st.com/resource/en/reference_manual/rm0432-stm32l4-series-system-memory-power-control-stmicroelectronics.pdf
    __HAL_RCC_DMA1_CLK_ENABLE();
    __HAL_RCC_DMAMUX1_CLK_ENABLE();
    oled_tx.Instance = DMA1_Channel3;
    oled_tx.Init = (DMA_InitTypeDef){
        .Request = DMA_REQUEST_I2C1_TX, .Direction = DMA_MEMORY_TO_PERIPH,
        .PeriphInc = DMA_PINC_DISABLE, .MemInc = DMA_MINC_ENABLE,
        .PeriphDataAlignment = DMA_PDATAALIGN_BYTE, .MemDataAlignment = DMA_MDATAALIGN_BYTE,
        .Mode = DMA_NORMAL, .Priority = DMA_PRIORITY_LOW,
    };
    if (HAL_DMA_Init(&oled_tx) != HAL_OK) {
        return false;
    }
    __HAL_LINKDMA(&oled, hdmatx, oled_tx);
    HAL_NVIC_SetPriority(DMA1_Channel3_IRQn, 3, 0);
    HAL_NVIC_SetPriority(I2C1_EV_IRQn, 3, 0);
    HAL_NVIC_SetPriority(I2C1_ER_IRQn, 3, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel3_IRQn);
    HAL_NVIC_EnableIRQ(I2C1_EV_IRQn);
    HAL_NVIC_EnableIRQ(I2C1_ER_IRQn);
    return true;
}

// init_oled(): resets the OLED and send its startup commands
static bool init_oled(void) {
    /* PB8/PB9 and PF12 used; the I2C timing uses 16 MHz. */
    // PB8 = I2C1 SCL and PB9 = I2C1 SDA
    // from: https://www.st.com/resource/en/datasheet/stm32l4r5zi.pdf
    // PF12 is the reset pin
    GPIO_InitTypeDef bus = {.Pin = GPIO_PIN_8 | GPIO_PIN_9, .Mode = GPIO_MODE_AF_OD,
                            .Pull = GPIO_PULLUP, .Speed = GPIO_SPEED_FREQ_LOW,
                            .Alternate = GPIO_AF4_I2C1};
    HAL_GPIO_Init(GPIOB, &bus);
    GPIO_InitTypeDef reset = {.Pin = GPIO_PIN_12, .Mode = GPIO_MODE_OUTPUT_PP,
                              .Speed = GPIO_SPEED_FREQ_LOW};
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_12, GPIO_PIN_SET);
    HAL_GPIO_Init(GPIOF, &reset);
    HAL_Delay(10);
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_12, GPIO_PIN_RESET);
    HAL_Delay(10);
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_12, GPIO_PIN_SET);
    HAL_Delay(100);

    if (!MX_I2C1_Init()) {
        return false;
    }
    // try both OLED addresses. STM32 HAL expects the 7-bit address shifted left by one.
    // SSD1327 7-bit I2C addresses are 0x3D and 0x3C, depending on SA0.
    // from: https://files.waveshare.com/upload/a/ac/SSD1327-datasheet.pdf
    // HAL requires the 7-bit address shifted left by one.
    // from: https://pigweed.googlesource.com/third_party/github/STMicroelectronics/stm32l4xx_hal_driver/+/9af77264a21c05e42ec919f09cba5ced6398d87e/Src/stm32l4xx_hal_i2c.c
    address = 0x3d << 1;
    if (HAL_I2C_IsDeviceReady(&oled, address, 2, 15) != HAL_OK) {
        address = 0x3c << 1;
        if (HAL_I2C_IsDeviceReady(&oled, address, 2, 15) != HAL_OK) {
            return false;
        }
    }
    // SSD1327 startup command/parameter pairs.
    // 0x81: contrast, 0xA0: remap, 0xA1: start line, 0xA2: display offset.
    // 0xA8: multiplex ratio, 0xB1: phase length, 0xB3: clock divider/oscillator.
    // 0xAB: function selection A, 0xB6: second precharge period.
    // 0xBE: VCOMH voltage, 0xBC: precharge voltage, 0xD5: function selection B.
    // from: https://files.waveshare.com/upload/a/ac/SSD1327-datasheet.pdf
    static const uint8_t settings[][2] = {
        {0x81, 0x70}, {0xa0, 0x51}, {0xa1, 0x00},
        {0xa2, 0x00}, {0xa8, 0x7f}, {0xb1, 0x11}, {0xb3, 0x00},
        {0xab, 0x01}, {0xb6, 0x04}, {0xbe, 0x0f}, {0xbc, 0x08},
        {0xd5, 0x62},
    };
    // 0xFD/0x12 unlocks commands; 0xAE turns the display off during setup.
    if (!oled_command(0xfd, 0x12, true) || !oled_command(0xae, 0, false)) {
        return false;
    }
    for (unsigned i = 0; i < sizeof(settings) / sizeof(settings[0]); ++i) {
        if (!oled_command(settings[i][0], settings[i][1], true)) {
            return false;
        }
    }
    // 0xB9 selects the default linear grayscale table; 0xA4 selects normal display.
    if (!oled_command(0xb9, 0, false) || !oled_command(0xa4, 0, false)) {
        return false;
    }

    return MX_I2C1_DMA_Init();
}

// DMA1_Channel3_IRQHandler(): lets HAL handle OLED DMA transfer interrupts
void DMA1_Channel3_IRQHandler(void) {
    HAL_DMA_IRQHandler(&oled_tx);
}

// I2C1_EV_IRQHandler(): lets HAL handle regular I2C events during an OLED transfer
void I2C1_EV_IRQHandler(void) {
    HAL_I2C_EV_IRQHandler(&oled);
}

// I2C1_ER_IRQHandler(): lets HAL handle I2C errors during an OLED transfer
void I2C1_ER_IRQHandler(void) {
    HAL_I2C_ER_IRQHandler(&oled);
}

// encoder_ab(): combines the encoder's clock and data pin levels into a two-bit position
static uint8_t encoder_ab(void) {
    // GPIO IDR (input data register) provides the current pin logic levels.
    // from: https://www.st.com/resource/en/reference_manual/rm0432-stm32l4-series-system-memory-power-control-stmicroelectronics.pdf
    uint8_t clock;
    uint8_t data;
    if (GPIOA->IDR & GPIO_PIN_0) {
        clock = 2;
    } else {
        clock = 0;
    }
    if (GPIOD->IDR & GPIO_PIN_15) {
        data = 1;
    } else {
        data = 0;
    }
    return clock | data;
}

// mixerPanelInit(): sets up the OLED and encoder, then prepare to load the track list
void MixerPanelInit(void) {
    if (!init_oled()) {
        return;
    }
    GPIO_InitTypeDef input = {.Pin = GPIO_PIN_0, .Mode = GPIO_MODE_INPUT,
                              .Pull = GPIO_PULLUP};
    HAL_GPIO_Init(GPIOA, &input);
    input.Pin = GPIO_PIN_14 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOD, &input);
    previous_ab = encoder_ab();
    button_raw = button_stable = (GPIOD->IDR & GPIO_PIN_14) != 0;
    button_changed = button_pressed = HAL_GetTick();
    decks[0].state = decks[1].state = MIX_EMPTY;
    message = "READING SD";
    dirty = enabled = true;
    encoder_ready = true;
}

// mixerPanelTick(): samples the encoder and button from SysTick so turns and presses are recorded promptly
void MixerPanelTick(void) {
    if (!encoder_ready) {
        return;
    }
    // four previous states times four current states gives 16 possible transitions.
    static const int8_t transition[16] = {
        0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0,
    };
    const uint8_t ab = encoder_ab();
    if ((ab ^ previous_ab) == 3) {
        encoder_count = 0;
    } else {
        encoder_count += transition[(previous_ab << 2) | ab];
    }
    previous_ab = ab;
    // four valid transitions make one encoder click in either direction.
    if (encoder_count == 4 || encoder_count == -4) {
        const int next = encoder_steps + encoder_count / 4;
        if (next >= -255 && next <= 255) {
            encoder_steps = next;
        }
        encoder_count = 0;
    }

    const uint8_t raw = (GPIOD->IDR & GPIO_PIN_14) != 0;
    const uint32_t now = HAL_GetTick();
    if (raw != button_raw) {
        button_raw = raw;
        button_changed = now;
    }
    // wait 20 ms for switch bounce to settle. A press of 700 ms or more counts as a hold.
    if (raw != button_stable && now - button_changed >= 20) {
        button_stable = raw;
        if (!raw) {
            button_pressed = now;
        } else {
            if (now - button_pressed >= 700) {
                encoder_action = HOLD;
            } else {
                encoder_action = PRESS;
            }
        }
    }
}

// mixerPanelDisplay(): advances the current display transfer or send a new frame when the screen needs it
void MixerPanelDisplay(uint32_t now) {
    if (!enabled) {
        return;
    }
    if (display_transfer != DISPLAY_IDLE) {
        if (HAL_I2C_GetState(&oled) != HAL_I2C_STATE_READY) {
            if (now - last_frame > 450) {
                enabled = false;
            }
            return;
        }
        if (HAL_I2C_GetError(&oled) != HAL_I2C_ERROR_NONE) {
            enabled = false;
            return;
        }
        if (display_transfer == DISPLAY_WINDOW) {
            display_transfer = DISPLAY_PIXELS;
            if (HAL_I2C_Master_Transmit_DMA(&oled, address, frame, sizeof(frame)) != HAL_OK) {
                enabled = false;
            }
            return;
        }
        display_transfer = DISPLAY_IDLE;
        static bool lit;
        // SSD1327 command 0xAF turns on the display after the first frame.
        // from: https://files.waveshare.com/upload/a/ac/SSD1327-datasheet.pdf
        if (!lit) {
            lit = enabled = oled_command(0xaf, 0, false);
        }
    }
    // wait 250 ms between updates to cap full-screen transfers at four per second.
    if (!enabled || !dirty || now - last_frame < 250) {
        return;
    }
    draw_panel();
    dirty = false;
    last_frame = now;
    display_transfer = DISPLAY_WINDOW;
    if (HAL_I2C_Master_Transmit_DMA(&oled, address, window, sizeof(window)) != HAL_OK) {
        enabled = false;
    }
}

// mixerPanelRequest(): turns encoder input and display updates into the next request for the Daisy
bool MixerPanelRequest(uint32_t now, PanelRequest *request) {
    if (!enabled) {
        return false;
    }
    // preserve the Cortex-M interrupt mask while copying and clearing shared encoder data.
    // local protocol request fields below are defined by mixer_panel.h and mixer_protocol.h.
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    const int steps = encoder_steps;
    const uint8_t action = encoder_action;
    encoder_steps = 0;
    encoder_action = 0;
    __set_PRIMASK(primask);
    if (steps && catalog == CATALOG_READY && count) {
        const int position = (selected + steps) % count;
        if (position < 0) {
            selected = position + count;
        } else {
            selected = position;
        }
        message = NULL;
        dirty = true;
    }
    if (action && catalog == CATALOG_READY && count) {
        if (action == HOLD) {
            message = "CUEING";
        } else {
            message = "LOADING";
        }
        dirty = true;
        if (action == HOLD) {
            *request = (PanelRequest){MIX_AUTO_CUE, 0, tracks[selected], 3000};
        } else {
            *request = (PanelRequest){MIX_AUTO_PLAY, 0, tracks[selected], 3000};
        }
    } else if (catalog == SCAN ||
               (action && (catalog == CATALOG_FAILED || (catalog == CATALOG_READY && !count)))) {
        message = "READING SD";
        dirty = true;
        *request = (PanelRequest){MIX_LIBRARY, 0, MIX_LIBRARY_SCAN, 3000};
    } else if (catalog == CATALOG_PAGES) {
        *request = (PanelRequest){MIX_LIBRARY, 0, page, 200};
    } else if (now - last_poll >= 30) {
        // poll one field every 30 ms. two fields on each of two decks take at least 120 ms.
        last_poll = now;
        *request = (PanelRequest){MIX_PANEL, poll_field % 2, poll_field / 2, 120};
        poll_field = (poll_field + 1) % 4;
    } else {
        return false;
    }
    return true;
}

// mixerPanelReply(): uses a Daisy reply to update the track list, deck display, or error message
void MixerPanelReply(const PanelRequest *request, int reply) {
    // reply formats and MIX_* constants belong to the project-specific mixer_protocol.h.
    if (request->command == MIX_LIBRARY) {
        if (reply < 0 || (request->value == MIX_LIBRARY_SCAN && reply != MIX_OK)) {
            catalog = CATALOG_FAILED;
            count = 0;
            if (reply < 0) {
                message = "DAISY LINK ERROR";
            } else {
                message = "SD ERROR / RETRY";
            }
        } else if (request->value == MIX_LIBRARY_SCAN) {
            count = selected = first_visible = page = 0;
            catalog = CATALOG_PAGES;
        } else {
            for (unsigned bit = 0; bit < 8; ++bit) {
                const unsigned track = page * 8 + bit;
                if (track && (reply & (1U << bit))) {
                    tracks[count++] = track;
                }
            }
            if (++page == MIX_LIBRARY_BYTES) {
                catalog = CATALOG_READY;
                if (count) {
                    message = NULL;
                } else {
                    message = "NO NUMBERED TRACKS";
                }
            }
        }
        dirty = true;
    } else if (request->command == MIX_PANEL) {
        if (reply < 0) {
            return;
        }
        const unsigned deck = request->deck;
        if (request->value == MIX_PANEL_TRACK) {
            if (decks[deck].track != reply) {
                decks[deck].track = reply;
                memset(decks[deck].peaks, 0, PEAKS);
                dirty = true;
            }
        } else {
            const uint8_t state = reply >> 4;
            if (state != MIX_PLAYING && state != MIX_PAUSED && state != MIX_EMPTY &&
                state != MIX_ENDED && state != MIX_IO_ERROR) {
                return;
            }
            if (state != decks[deck].state || state == MIX_PLAYING) {
                dirty = true;
            }
            decks[deck].state = state;
            if (state == MIX_PLAYING) {
                memmove(decks[deck].peaks, decks[deck].peaks + 1, PEAKS - 1);
                decks[deck].peaks[PEAKS - 1] = reply & 15;
            } else if (state == MIX_EMPTY || state == MIX_IO_ERROR) {
                memset(decks[deck].peaks, 0, PEAKS);
            }
        }
    } else {
        if (reply == MIX_ASSIGNED_A || reply == MIX_ASSIGNED_B) {
            const unsigned deck = reply - MIX_ASSIGNED_A;
            decks[deck].track = request->value;
            if (request->command == MIX_AUTO_PLAY) {
                decks[deck].state = MIX_PLAYING;
            } else {
                decks[deck].state = MIX_PAUSED;
            }
            memset(decks[deck].peaks, 0, PEAKS);
            message = NULL;
        } else if (reply == MIX_DECKS_BUSY) {
            message = "BOTH DECKS BUSY";
        } else if (reply == MIX_BAD_WAV || reply == MIX_BAD_FLAC) {
            message = "UNSUPPORTED TRACK";
        } else {
            if (reply < 0) {
                message = "DAISY LINK ERROR";
            } else {
                message = "SD READ ERROR";
            }
        }
        dirty = true;
    }
}
