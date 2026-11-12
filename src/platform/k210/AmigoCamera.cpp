#include "configuration.h"

#ifdef USE_AMIGO_CAMERA

#include "AmigoCamera.h"
#include "dvp.h"
#include "fpioa.h"
#include "i2c.h"
#include "plic.h"
#include "sysctl.h"

// The DVP's pins (as MaixPy-v1's defaults, which the Amigo uses)
#define CAM_PIN_SDA 40
#define CAM_PIN_SCL 41
#define CAM_PIN_RST 42
#define CAM_PIN_VSYNC 43
#define CAM_PIN_PWDN 44
#define CAM_PIN_HREF 45
#define CAM_PIN_XCLK 46
#define CAM_PIN_PCLK 47

#define OV7740_ADDR 0x21
#define OV7740_REG_PID 0x0A
#define OV7740_REG_VER 0x0B
#define OV7740_PID 0x77
#define OV7740_XCLK 22000000 // MaixPy's rate for the OV7740

// DVP control bits, named as in the SDK's drivers. On the Amigo, with the PWDN
// bit set the OV7740 runs and the GC0328 is held powered down (clear, the
// reverse); the OV7740 runs with the RESET bit set.
#define CAM_RESET_LOW() (dvp->cmos_cfg &= ~DVP_CMOS_RESET)
#define CAM_RESET_HIGH() (dvp->cmos_cfg |= DVP_CMOS_RESET)
#define CAM_PWDN_LOW() (dvp->cmos_cfg |= DVP_CMOS_POWER_DOWN)
#define CAM_PWDN_HIGH() (dvp->cmos_cfg &= ~DVP_CMOS_POWER_DOWN)

// OV7740 setup from MaixPy-v1's ov7740.c (OpenMV, MIT licence): YUYV, QVGA
static const uint8_t ov7740Regs[][2] = {
    {0x47, 0x02}, {0x17, 0x27}, {0x04, 0x40}, {0x1B, 0x81}, {0x29, 0x17}, {0x5F, 0x03}, {0x3A, 0x09}, {0x33, 0x44},
    {0x68, 0x1A}, {0x14, 0x38}, {0x5F, 0x04}, {0x64, 0x00}, {0x67, 0x90}, {0x27, 0x80}, {0x45, 0x41}, {0x4B, 0x40},
    {0x36, 0x2f}, {0x11, 0x00}, {0x36, 0x3f}, {0x12, 0x00}, {0x17, 0x25}, {0x18, 0xa0}, {0x1a, 0xf0}, {0x31, 0x50},
    {0x32, 0x78}, {0x82, 0x3f}, {0x85, 0x08}, {0x86, 0x02}, {0x87, 0x01}, {0xd5, 0x10}, {0x0d, 0x34}, {0x19, 0x03},
    {0x2b, 0xf8}, {0x2c, 0x01}, {0x53, 0x00}, {0x89, 0x30}, {0x8d, 0x30}, {0x8f, 0x85}, {0x93, 0x30}, {0x95, 0x85},
    {0x99, 0x30}, {0x9b, 0x85}, {0xac, 0x6E}, {0xbe, 0xff}, {0xbf, 0x00}, {0x38, 0x14}, {0xe9, 0x00}, {0x3D, 0x08},
    {0x3E, 0x80}, {0x3F, 0x40}, {0x40, 0x7F}, {0x41, 0x6A}, {0x42, 0x29}, {0x49, 0x64}, {0x4A, 0xA1}, {0x4E, 0x13},
    {0x4D, 0x50}, {0x44, 0x58}, {0x4C, 0x1A}, {0x4E, 0x14}, {0x38, 0x11}, {0x84, 0x70},
};

// Frame buffers, read through their uncached alias (0x8xxxxxxx -> 0x4xxxxxxx):
// the DVP writes RAM directly, behind the CPU's cache
static uint32_t displayMem[AmigoCamera::WIDTH * AmigoCamera::HEIGHT / 2] __attribute__((aligned(64)));
static uint8_t aiMem[AmigoCamera::WIDTH * AmigoCamera::HEIGHT * 3] __attribute__((aligned(64)));
#define UNCACHED(p) ((uintptr_t)(p) - 0x40000000)

// Capture state: a frame is converted from the start of the next one after
// it's wanted, and done at that frame's end
enum CaptureState : uint8_t { CAPTURE_IDLE, CAPTURE_WANTED, CAPTURE_CONVERTING, CAPTURE_DONE };
static volatile uint8_t captureState = CAPTURE_IDLE;

static int dvpIrq(void *)
{
    if (dvp_get_interrupt(DVP_STS_FRAME_FINISH)) {
        dvp_clear_interrupt(DVP_STS_FRAME_FINISH);
        if (captureState == CAPTURE_CONVERTING)
            captureState = CAPTURE_DONE;
    } else {
        if (captureState == CAPTURE_WANTED) {
            dvp_start_convert();
            captureState = CAPTURE_CONVERTING;
        }
        dvp_clear_interrupt(DVP_STS_FRAME_START);
    }
    return 0;
}

// The OV7740's registers go through I2C2, as in MaixPy-v1: the DVP's own SCCB
// controller only reaches the GC0328
static void sccbWrite(uint8_t reg, uint8_t value)
{
    uint8_t buf[2] = {reg, value};
    i2c_send_data(I2C_DEVICE_2, buf, sizeof(buf));
}

static int sccbRead(uint8_t reg)
{
    uint8_t value;
    if (i2c_send_data(I2C_DEVICE_2, &reg, 1) != 0 || i2c_recv_data(I2C_DEVICE_2, nullptr, 0, &value, 1) != 0)
        return -1;
    return value;
}

bool AmigoCamera::begin()
{
    fpioa_set_function(CAM_PIN_PCLK, FUNC_CMOS_PCLK);
    fpioa_set_function(CAM_PIN_XCLK, FUNC_CMOS_XCLK);
    fpioa_set_function(CAM_PIN_HREF, FUNC_CMOS_HREF);
    fpioa_set_function(CAM_PIN_PWDN, FUNC_CMOS_PWDN);
    fpioa_set_function(CAM_PIN_VSYNC, FUNC_CMOS_VSYNC);
    fpioa_set_function(CAM_PIN_RST, FUNC_CMOS_RST);
    fpioa_set_function(CAM_PIN_SCL, FUNC_I2C2_SCLK);
    fpioa_set_function(CAM_PIN_SDA, FUNC_I2C2_SDA);
    i2c_init(I2C_DEVICE_2, OV7740_ADDR, 7, 100000);

    dvp_init(8);
    dvp_set_xclk_rate(OV7740_XCLK);

    // Select the OV7740, power it up and take it out of reset
    CAM_PWDN_LOW();
    CAM_RESET_LOW();
    delay(10);
    CAM_RESET_HIGH();
    delay(30);
    int pid = sccbRead(OV7740_REG_PID);
    if (pid != OV7740_PID) {
        LOG_WARN("Camera: no OV7740 (PID %d)", pid);
        return false;
    }
    LOG_INFO("Camera: OV7740 version 0x%02x", sccbRead(OV7740_REG_VER));

    sccbWrite(0x12, 0x80); // reset all registers
    delay(10);
    for (const auto &reg : ov7740Regs) {
        sccbWrite(reg[0], reg[1]);
        delay(2); // MaixPy waits between writes to an OV sensor
    }
    // Mounted upside down: mirror and flip (MaixPy's set_hmirror() and set_vflip())
    int r0c = sccbRead(0x0C), r16 = sccbRead(0x16);
    if (r0c >= 0 && r16 >= 0) {
        sccbWrite(0x0C, r0c | 0xC0);
        sccbWrite(0x16, (r16 & 0xEE) | 0x11); // horizontal start point, for the mirror
    }

    dvp_set_image_format(DVP_CFG_YUV_FORMAT);
    dvp_disable_burst();
    dvp_disable_auto();
    dvp_set_output_enable(DVP_OUTPUT_AI, 1);
    dvp_set_output_enable(DVP_OUTPUT_DISPLAY, 1);
    dvp_set_image_size(WIDTH, HEIGHT);
    uint32_t ai = (uint32_t)(uintptr_t)aiMem;
    dvp_set_ai_addr(ai, ai + WIDTH * HEIGHT, ai + WIDTH * HEIGHT * 2);
    dvp_set_display_addr((uint32_t)(uintptr_t)displayMem);

    dvp_config_interrupt(DVP_CFG_START_INT_ENABLE | DVP_CFG_FINISH_INT_ENABLE, 0);
    plic_set_priority(IRQN_DVP_INTERRUPT, 2);
    plic_irq_register(IRQN_DVP_INTERRUPT, dvpIrq, nullptr);
    dvp_clear_interrupt(DVP_STS_FRAME_START | DVP_STS_FRAME_FINISH);
    dvp_config_interrupt(DVP_CFG_START_INT_ENABLE | DVP_CFG_FINISH_INT_ENABLE, 1);
    plic_irq_enable(IRQN_DVP_INTERRUPT);
    return true;
}

void AmigoCamera::end()
{
    plic_irq_disable(IRQN_DVP_INTERRUPT);
    dvp_config_interrupt(DVP_CFG_START_INT_ENABLE | DVP_CFG_FINISH_INT_ENABLE, 0);
    dvp_clear_interrupt(DVP_STS_FRAME_START | DVP_STS_FRAME_FINISH);
    CAM_PWDN_HIGH(); // OV7740 powered down (the GC0328 selected, but not set up)
}

bool AmigoCamera::capture(uint32_t timeoutMs)
{
    captureState = CAPTURE_WANTED;
    uint32_t start = millis();
    while (captureState != CAPTURE_DONE) {
        if (millis() - start > timeoutMs) {
            captureState = CAPTURE_IDLE;
            return false;
        }
        delay(1);
    }
    captureState = CAPTURE_IDLE;
    return true;
}

const uint32_t *AmigoCamera::rgb565()
{
    return (const uint32_t *)UNCACHED(displayMem);
}

const uint8_t *AmigoCamera::grey()
{
    return (const uint8_t *)UNCACHED(aiMem) + WIDTH * HEIGHT; // green plane
}

#endif
