#include "configuration.h"

#ifdef USE_AMIGO_LCD

#include "AmigoLCD.h"
#include "atomic.h"
#include "clint.h"
#include "dmac.h"
#include "encoding.h"
#include "entry.h"
#include "fpioa.h"
#include "gpiohs.h"
#include "sysctl.h"
// Explicit path: on a case-insensitive file system "spi.h" finds Arduino's SPI.h
#include "kendryte-standalone-sdk/lib/drivers/include/spi.h"

// The bus layer is the one of the Maix_Amigo repository's Amigo_ILI9486 driver,
// configured like MaixPy-v1's st7789.c (octal mode).
//
// The SDK's spi_send_data_normal_dma() moves data in bursts of 4 words, and a
// transfer shorter than that (a command byte) goes out with stray words after
// it: commands and their parameters go through the FIFO directly (busFifo).

#define LCD_SPI SPI_DEVICE_0
#define LCD_DMA ((dmac_channel_number_t)AMIGO_LCD_DMA_CH)
#define LCD_FIFO_DEPTH 32

#define CMD_SOFTWARE_RESET 0x01
#define CMD_SLEEP_IN 0x10
#define CMD_SLEEP_OFF 0x11
#define CMD_NORMAL_DISP_ON 0x13
#define CMD_INVERSION_ON 0x21
#define CMD_DISPLAY_OFF 0x28
#define CMD_DISPLAY_ON 0x29
#define CMD_COLUMN_ADDR_SET 0x2A
#define CMD_PAGE_ADDR_SET 0x2B
#define CMD_MEMORY_WRITE 0x2C
#define CMD_MEMORY_ACCESS 0x36
#define CMD_PIXEL_FORMAT 0x3A
#define CMD_POWER_SETTING 0xD0
#define CMD_VCOM_CONTROL 0xD1

// The panel is portrait (camera at the top), MADCTL 0x48 (MX + BGR), as MaixPy
// drives it on the Amigo. The landscape UI is turned in software.
#define PANEL_MADCTL 0x48
#define PANEL_WIDTH 320
#define PANEL_HEIGHT 480

static void busConfig(bool data, uint8_t bits)
{
    gpiohs_set_pin(AMIGO_LCD_DCX_GPIONUM, data ? GPIO_PV_HIGH : GPIO_PV_LOW);
    spi_init(LCD_SPI, SPI_WORK_MODE_0, SPI_FF_OCTAL, bits, 0);
    if (data)
        spi_init_non_standard(LCD_SPI, 0, bits, 0, SPI_AITM_AS_FRAME_FORMAT);
    else
        spi_init_non_standard(LCD_SPI, 8, 0, 0, SPI_AITM_AS_FRAME_FORMAT);
}

// One DMA transfer of len 32-bit FIFO words, a multiple of 4 (the DMA's burst)
static void busDma(const uint32_t *words, uint32_t len)
{
    volatile spi_t *s = spi[LCD_SPI];
    s->ctrlr0 = (s->ctrlr0 & ~(3U << 8)) | (SPI_TMOD_TRANS << 8); // transmit only
    s->dmacr = 0x2;                                               // DMA transmit
    s->ssienr = 1;
    sysctl_dma_select((sysctl_dma_channel_t)LCD_DMA, SYSCTL_DMA_SELECT_SSI0_TX_REQ);
    dmac_set_single_mode(LCD_DMA, words, (void *)&s->dr[0], DMAC_ADDR_INCREMENT, DMAC_ADDR_NOCHANGE, DMAC_MSIZE_4,
                         DMAC_TRANS_WIDTH_32, len);
    s->ser = 1U << AMIGO_LCD_SS;
    dmac_wait_done(LCD_DMA);
    while ((s->sr & 0x05) != 0x04) {
    } // TX FIFO empty, not busy
    s->ser = 0;
    s->ssienr = 0;
}

// Up to LCD_FIFO_DEPTH words from the CPU, the FIFO filled before the transfer
// starts so that it cannot run dry halfway
static void busFifo(const uint32_t *words, uint32_t len)
{
    volatile spi_t *s = spi[LCD_SPI];
    s->ctrlr0 = (s->ctrlr0 & ~(3U << 8)) | (SPI_TMOD_TRANS << 8); // transmit only
    s->dmacr = 0;
    s->ssienr = 1;
    for (uint32_t i = 0; i < len; i++)
        s->dr[0] = words[i];
    s->ser = 1U << AMIGO_LCD_SS;
    while ((s->sr & 0x05) != 0x04) {
    } // TX FIFO empty, not busy
    s->ser = 0;
    s->ssienr = 0;
}

static void writeCommand(uint8_t cmd, const uint8_t *data = nullptr, uint8_t len = 0)
{
    uint32_t words[LCD_FIFO_DEPTH];
    words[0] = cmd;
    busConfig(false, 8);
    busFifo(words, 1);
    if (len) {
        for (uint8_t i = 0; i < len; i++)
            words[i] = data[i];
        busConfig(true, 8);
        busFifo(words, len);
    }
}

// Framebuffer in panel layout: PANEL_HEIGHT rows of PANEL_WIDTH pixels, two
// pixels per 32-bit word, the left one in the high half (sent first). The CPU
// and the DMA both use its uncached alias (0x8xxxxxxx -> 0x4xxxxxxx), so the
// DMA, which reads RAM directly, never sees data still in the CPU's cache.
#define FB_WORDS_PER_ROW (PANEL_WIDTH / 2)
static uint32_t fbMem[PANEL_HEIGHT * FB_WORDS_PER_ROW];
static uint32_t *const fb = (uint32_t *)((uintptr_t)fbMem - 0x40000000);

// Sends panel rows py1..py2, whole
static void flushRows(uint16_t py1, uint16_t py2)
{
    uint8_t data[4] = {0, 0, (PANEL_WIDTH - 1) >> 8, (PANEL_WIDTH - 1) & 0xFF};
    writeCommand(CMD_COLUMN_ADDR_SET, data, 4);
    data[0] = py1 >> 8;
    data[1] = py1 & 0xFF;
    data[2] = py2 >> 8;
    data[3] = py2 & 0xFF;
    writeCommand(CMD_PAGE_ADDR_SET, data, 4);
    writeCommand(CMD_MEMORY_WRITE);
    busConfig(true, 32);
    busDma(&fb[py1 * FB_WORDS_PER_ROW], (uint32_t)(py2 - py1 + 1) * FB_WORDS_PER_ROW);
}

// Core 1 converts the UI's 1-bit picture into the framebuffer and sends it,
// so that core 0, which runs Meshtastic, only finds what changed. Core 0
// posts a job (a copy of the changed columns, their range, the color and the
// orientation) and wakes core 1 with a software interrupt; core 1 sleeps in
// wfi between jobs. The job lives in uncached memory, read and written by
// both cores. The LCD bus (SPI0 and its DMA channel) is shared with core 0's
// commands and camera frames: busLock.
#define UI_WIDTH TFT_WIDTH
#define UI_PAGES (TFT_HEIGHT / 8)

struct LcdJob {
    volatile uint32_t posted; // jobs posted by core 0
    volatile uint32_t done;   // jobs done by core 1
    volatile uint16_t minX, maxX;
    volatile uint16_t rgb;
    volatile uint8_t upright;
    uint8_t pixels[UI_WIDTH * UI_PAGES]; // as the OLEDDisplay buffer: pages of columns
};
static LcdJob jobMem __attribute__((aligned(64)));
static LcdJob *const job = (LcdJob *)((uintptr_t)&jobMem - 0x40000000);
static spinlock_t busLock = SPINLOCK_INIT;

// Converts UI column x (a panel row) from a 1-bit picture to the framebuffer
static void drawColumn(const uint8_t *pixels, uint16_t x, bool upright, uint32_t rgb)
{
    uint16_t py = upright ? x : PANEL_HEIGHT - 1 - x;
    uint32_t *row = &fb[py * FB_WORDS_PER_ROW];
    const uint8_t *column = pixels + x;
    for (uint16_t px = 0; px < PANEL_WIDTH; px += 2) {
        // Upright, panel column px shows UI row 319 - px; turned, row px
        uint16_t y0 = upright ? PANEL_WIDTH - 1 - px : px;
        uint16_t y1 = upright ? y0 - 1 : y0 + 1;
        uint32_t c0 = (column[(y0 >> 3) * UI_WIDTH] >> (y0 & 7)) & 1 ? rgb : 0;
        uint32_t c1 = (column[(y1 >> 3) * UI_WIDTH] >> (y1 & 7)) & 1 ? rgb : 0;
        row[px / 2] = (c0 << 16) | c1;
    }
}

static int core1Main(void *)
{
    // Woken by core 0's software interrupt, with no handler: wfi returns on a
    // pending interrupt even while they are disabled
    clear_csr(mstatus, MSTATUS_MIE);
    set_csr(mie, MIP_MSIP);
    while (true) {
        while (job->posted == job->done) {
            asm volatile("wfi");
            clint_ipi_clear(1);
        }
        uint32_t posted = job->posted;
        mb();
        uint16_t minX = job->minX, maxX = job->maxX;
        bool upright = job->upright;
        for (uint16_t x = minX; x <= maxX; x++)
            drawColumn(job->pixels, x, upright, job->rgb);
        spinlock_lock(&busLock);
        if (upright)
            flushRows(minX, maxX);
        else
            flushRows(PANEL_HEIGHT - 1 - maxX, PANEL_HEIGHT - 1 - minX);
        spinlock_unlock(&busLock);
        mb();
        job->done = posted;
    }
    return 0;
}

// Waits for core 1 to finish the job in progress
static void waitCore1()
{
    while (job->posted != job->done) {
    }
    mb();
}

// Screen calls flipScreenVertically() unless the user asked for a flipped
// screen: until then, the UI is turned by 180 degrees
bool AmigoLCD::upright = false;
bool AmigoLCD::settingsUpright = false;
bool AmigoLCD::turned = false;
bool AmigoLCD::orientationChanged = false;
bool AmigoLCD::cameraShown = false;

void AmigoLCD::applyOrientation()
{
    bool shown = settingsUpright != turned;
    if (shown != upright) {
        upright = shown;
        orientationChanged = true;
    }
}

void AmigoLCD::setTurned(bool turn)
{
    turned = turn;
    applyOrientation();
}

AmigoLCD::AmigoLCD(uint16_t width, uint16_t height)
{
    setGeometry(GEOMETRY_RAWMODE, width, height);
}

void AmigoLCD::setRGB(uint16_t color)
{
    if (color != rgb) {
        rgb = color;
        fullRedraw = true;
    }
}

bool AmigoLCD::connect()
{
    fpioa_set_function(AMIGO_LCD_RST_PIN, (fpioa_function_t)(FUNC_GPIOHS0 + AMIGO_LCD_RST_GPIONUM));
    fpioa_set_function(AMIGO_LCD_DCX_PIN, (fpioa_function_t)(FUNC_GPIOHS0 + AMIGO_LCD_DCX_GPIONUM));
    fpioa_set_function(AMIGO_LCD_CS_PIN, (fpioa_function_t)(FUNC_SPI0_SS0 + AMIGO_LCD_SS));
    fpioa_set_function(AMIGO_LCD_WR_PIN, FUNC_SPI0_SCLK);
    sysctl_set_spi0_dvp_data(1);
    // The Maixduino core never calls dmac_init()
    dmac_init();

    gpiohs_set_drive_mode(AMIGO_LCD_DCX_GPIONUM, GPIO_DM_OUTPUT);
    gpiohs_set_pin(AMIGO_LCD_DCX_GPIONUM, GPIO_PV_HIGH);
    gpiohs_set_drive_mode(AMIGO_LCD_RST_GPIONUM, GPIO_DM_OUTPUT);
    gpiohs_set_pin(AMIGO_LCD_RST_GPIONUM, GPIO_PV_LOW);
    spi_init(LCD_SPI, SPI_WORK_MODE_0, SPI_FF_OCTAL, 8, 0);
    spi_set_clk_rate(LCD_SPI, AMIGO_LCD_FREQ);
    delay(50);
    gpiohs_set_pin(AMIGO_LCD_RST_GPIONUM, GPIO_PV_HIGH);
    delay(50);

    // MaixPy-v1's sequence for the Amigo IPS panel (its "amigo_ips" config:
    // ILI9481, inverted): power setting, VCOM, sleep out, 16-bit pixels
    static const uint8_t power[] = {0x07, 0x42, 0x1B};
    static const uint8_t vcom[] = {0x00, 0x05, 0x0C};
    static const uint8_t pixfmt = 0x55;
    static const uint8_t madctl = PANEL_MADCTL;
    writeCommand(CMD_SOFTWARE_RESET);
    delay(50);
    writeCommand(CMD_POWER_SETTING, power, sizeof(power));
    writeCommand(CMD_VCOM_CONTROL, vcom, sizeof(vcom));
    writeCommand(CMD_SLEEP_OFF);
    delay(120);
    writeCommand(CMD_PIXEL_FORMAT, &pixfmt, 1);
    delay(10);
    writeCommand(CMD_MEMORY_ACCESS, &madctl, 1);
    // The panel shows inverted colors unless the controller's inversion is on
    writeCommand(CMD_INVERSION_ON);
    writeCommand(CMD_NORMAL_DISP_ON);

    memset(fb, 0, sizeof(fbMem));
    flushRows(0, PANEL_HEIGHT - 1);
    writeCommand(CMD_DISPLAY_ON);
    fullRedraw = true;

    static bool core1Started = false;
    if (!core1Started) {
        core1Started = true;
        register_core1(core1Main, nullptr);
    }
    return true;
}

// Screen's OLED commands: power and orientation. Brightness and contrast, the
// only commands with parameters, never get here (setBrightness() is a no-op).
void AmigoLCD::sendCommand(uint8_t com)
{
    switch (com) {
    case DISPLAYOFF:
        spinlock_lock(&busLock);
        writeCommand(CMD_DISPLAY_OFF);
        writeCommand(CMD_SLEEP_IN);
        spinlock_unlock(&busLock);
        break;
    case DISPLAYON:
        spinlock_lock(&busLock);
        writeCommand(CMD_SLEEP_OFF);
        delay(5); // the controller takes 5 ms to leave sleep
        writeCommand(CMD_DISPLAY_ON);
        spinlock_unlock(&busLock);
        break;
    case SEGREMAP:
    case SEGREMAP | 0x01:
        segRemap = com & 0x01;
        break;
    case COMSCANDEC:
    case COMSCANINC: {
        // flipScreenVertically() sends SEGREMAP | 1 then COMSCANDEC; anything
        // else (resetOrientation(), mirrorScreen()) leaves the UI turned
        settingsUpright = com == COMSCANDEC && segRemap;
        applyOrientation();
        break;
    }
    default:
        break;
    }
}

void AmigoLCD::showCamera(const uint32_t *frame, uint16_t width, uint16_t height)
{
    if (!cameraShown) {
        cameraShown = true;
        waitCore1(); // display() posts nothing more while the camera is shown
        memset(fb, 0, sizeof(fbMem));
    }
    // Camera column cx is a UI column (x0 + cx), so a panel row, as drawColumn()
    uint16_t x0 = (PANEL_HEIGHT - width) / 2, y0 = (PANEL_WIDTH - height) / 2;
    for (uint16_t cx = 0; cx < width; cx++) {
        uint16_t x = x0 + cx;
        uint16_t *row = (uint16_t *)&fb[(upright ? x : PANEL_HEIGHT - 1 - x) * FB_WORDS_PER_ROW];
        for (uint16_t cy = 0; cy < height; cy++) {
            uint32_t pos = (uint32_t)cy * width + cx;
            uint16_t c = frame[pos / 2] >> ((pos & 1) ? 0 : 16);
            uint16_t y = y0 + cy;
            uint16_t px = upright ? PANEL_WIDTH - 1 - y : y;
            row[px ^ 1] = c; // the left pixel of a word is its high half
        }
    }
    spinlock_lock(&busLock);
    flushRows((PANEL_HEIGHT - width) / 2, (PANEL_HEIGHT + width) / 2 - 1);
    spinlock_unlock(&busLock);
}

void AmigoLCD::endCamera()
{
    cameraShown = false;
    orientationChanged = true; // the next display() redraws the whole UI
}

// Sends the UI columns that changed since the last call: each is a panel row
void AmigoLCD::display(void)
{
    if (cameraShown)
        return;
    uint16_t minX = UINT16_MAX, maxX = 0;
    if (fullRedraw || orientationChanged) {
        fullRedraw = false;
        orientationChanged = false;
        minX = 0;
        maxX = displayWidth - 1;
        memcpy(buffer_back, buffer, displayBufferSize);
    } else {
        for (uint32_t pos = 0; pos < displayBufferSize; pos++) {
            if (buffer[pos] != buffer_back[pos]) {
                uint16_t x = pos % displayWidth;
                if (x < minX)
                    minX = x;
                if (x > maxX)
                    maxX = x;
                buffer_back[pos] = buffer[pos];
            }
        }
        if (minX > maxX)
            return;
    }

    // To core 1: the changed columns of each page, and what to do with them
    waitCore1();
    for (uint16_t page = 0; page < UI_PAGES; page++)
        memcpy(&job->pixels[page * UI_WIDTH + minX], &buffer[page * UI_WIDTH + minX], maxX - minX + 1);
    job->minX = minX;
    job->maxX = maxX;
    job->rgb = rgb;
    job->upright = upright;
    mb();
    job->posted = job->posted + 1;
    mb();
    clint_ipi_send(1);
}

#endif
