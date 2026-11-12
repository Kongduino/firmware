#include "QrScanner.h"

#if defined(BOARD_SIPEED_MAIX_AMIGO) && defined(USE_AMIGO_CAMERA)

#include "AmigoCamera.h"
#include "AmigoLCD.h"
#include "Channels.h"
#include "DisplayFormatters.h"
#include "MeshService.h"
#include "NodeDB.h"
#include "graphics/Screen.h"
#include "input/InputBroker.h"
#include "main.h"
#include "mesh/generated/meshtastic/apponly.pb.h"
#include "mesh/mesh-pb-constants.h"
#include "quirc/quirc.h"

#define QR_SCAN_TIMEOUT_MS 60000

QrScanner *qrScanner;

void startQrScanner()
{
    if (qrScanner)
        qrScanner->start();
}

bool qrScannerHandleInput(const InputEvent *event)
{
    if (!qrScanner || !qrScanner->isRunning())
        return false;
    // Any input while the camera's picture is shown cancels the scan
    if (event->inputEvent != INPUT_BROKER_NONE)
        qrScanner->stop();
    return true;
}

// The ChannelSet of the last code read, and whether it adds channels rather
// than replacing them (?add=true)
static meshtastic_ChannelSet scannedSet;
static bool scannedAdd;
static char confirmMessage[200];

// Base64url (RFC 4648 section 5) without padding, as in channel URLs; also
// takes the standard alphabet. Returns the decoded length, or -1.
static int base64UrlDecode(const char *in, size_t inLen, uint8_t *out, size_t outSize)
{
    uint32_t acc = 0;
    int bits = 0;
    size_t n = 0;
    for (size_t i = 0; i < inLen; i++) {
        char c = in[i];
        int v;
        if (c >= 'A' && c <= 'Z')
            v = c - 'A';
        else if (c >= 'a' && c <= 'z')
            v = c - 'a' + 26;
        else if (c >= '0' && c <= '9')
            v = c - '0' + 52;
        else if (c == '-' || c == '+')
            v = 62;
        else if (c == '_' || c == '/')
            v = 63;
        else if (c == '=')
            break;
        else
            return -1;
        acc = (acc << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n >= outSize)
                return -1;
            out[n++] = (acc >> bits) & 0xFF;
        }
    }
    return n;
}

// Parses a Meshtastic channel URL (https://meshtastic.org/e/#..., or /e/?add=true#...)
static bool parseChannelUrl(const char *url, size_t len)
{
    char text[QUIRC_MAX_PAYLOAD + 1];
    if (len > QUIRC_MAX_PAYLOAD)
        return false;
    memcpy(text, url, len);
    text[len] = '\0';

    const char *path = strstr(text, "meshtastic.org/e/");
    const char *hash = strchr(text, '#');
    if (!path || !hash || hash < path)
        return false;
    const char *add = strstr(path, "add=true");
    scannedAdd = add && add < hash;

    uint8_t bytes[meshtastic_ChannelSet_size];
    int n = base64UrlDecode(hash + 1, strlen(hash + 1), bytes, sizeof(bytes));
    if (n <= 0)
        return false;
    memset(&scannedSet, 0, sizeof(scannedSet));
    return pb_decode_from_bytes(bytes, n, meshtastic_ChannelSet_fields, &scannedSet) && scannedSet.settings_count > 0;
}

static void applyScannedSet()
{
    if (scannedAdd) {
        // Into the free secondary slots
        uint8_t next = 1;
        for (pb_size_t i = 0; i < scannedSet.settings_count; i++) {
            while (next < MAX_NUM_CHANNELS && channels.getByIndex(next).role != meshtastic_Channel_Role_DISABLED)
                next++;
            if (next >= MAX_NUM_CHANNELS) {
                LOG_WARN("QR scanner: no free channel slot for %s", scannedSet.settings[i].name);
                break;
            }
            meshtastic_Channel ch = meshtastic_Channel_init_default;
            ch.index = next;
            ch.role = meshtastic_Channel_Role_SECONDARY;
            ch.has_settings = true;
            ch.settings = scannedSet.settings[i];
            channels.setChannel(ch);
        }
    } else {
        for (uint8_t i = 0; i < MAX_NUM_CHANNELS; i++) {
            meshtastic_Channel ch = meshtastic_Channel_init_default;
            ch.index = i;
            if (i < scannedSet.settings_count) {
                ch.role = i == 0 ? meshtastic_Channel_Role_PRIMARY : meshtastic_Channel_Role_SECONDARY;
                ch.has_settings = true;
                ch.settings = scannedSet.settings[i];
            } else {
                ch.role = meshtastic_Channel_Role_DISABLED;
            }
            channels.setChannel(ch);
        }
        if (scannedSet.has_lora_config) {
            // The code's radio settings, but our own region if it has none, and
            // our own transmit settings
            meshtastic_Config_LoRaConfig lora = scannedSet.lora_config;
            if (lora.region == meshtastic_Config_LoRaConfig_RegionCode_UNSET)
                lora.region = config.lora.region;
            lora.tx_enabled = config.lora.tx_enabled;
            lora.tx_power = config.lora.tx_power;
            config.lora = lora;
            config.has_lora = true;
        }
    }
    channels.onConfigChanged();
    service->reloadConfig(SEGMENT_CONFIG | SEGMENT_CHANNELS);
    rebootAtMsec = millis() + DEFAULT_REBOOT_SECONDS * 1000;
    LOG_INFO("QR scanner: channels %s, rebooting", scannedAdd ? "added" : "replaced");
}

static void confirmScannedSet()
{
    size_t len = snprintf(confirmMessage, sizeof(confirmMessage), "%s channel%s:\n", scannedAdd ? "Add" : "Join",
                          scannedSet.settings_count > 1 ? "s" : "");
    for (pb_size_t i = 0; i < scannedSet.settings_count && len < sizeof(confirmMessage); i++) {
        const char *name = scannedSet.settings[i].name;
        if (!name[0] && i == 0 && scannedSet.has_lora_config)
            name = DisplayFormatters::getModemPresetDisplayName(scannedSet.lora_config.modem_preset, false,
                                                                scannedSet.lora_config.use_preset);
        len += snprintf(confirmMessage + len, sizeof(confirmMessage) - len, "%s%s", i ? ", " : "",
                        name[0] ? name : "(no name)");
    }
    if (!scannedAdd && scannedSet.has_lora_config && len < sizeof(confirmMessage))
        snprintf(confirmMessage + len, sizeof(confirmMessage) - len, "\nRadio: %s",
                 DisplayFormatters::getModemPresetDisplayName(scannedSet.lora_config.modem_preset, false,
                                                              scannedSet.lora_config.use_preset));

    static const char *options[] = {"Cancel", "Apply and reboot"};
    graphics::BannerOverlayOptions banner;
    banner.message = confirmMessage;
    banner.durationMs = 60000;
    banner.optionsArrayPtr = options;
    banner.optionsCount = 2;
    banner.bannerCallback = [](int selected) -> void {
        if (selected == 1)
            applyScannedSet();
    };
    screen->showOverlayBanner(banner);
}

QrScanner::QrScanner() : OSThread("QrScanner")
{
    disable();
}

void QrScanner::start()
{
    if (running)
        return;
    if (!decoder) {
        decoder = quirc_new();
        if (!decoder || quirc_resize(decoder, AmigoCamera::WIDTH, AmigoCamera::HEIGHT) < 0) {
            LOG_ERROR("QR scanner: no memory for the decoder");
            return;
        }
    }
    if (!AmigoCamera::begin()) {
        if (screen)
            screen->showSimpleBanner("No camera", 3000);
        return;
    }
    running = true;
    startedMs = millis();
    LOG_INFO("QR scanner started");
    setIntervalFromNow(0);
    enabled = true;
}

void QrScanner::stop()
{
    if (!running)
        return;
    running = false;
    AmigoCamera::end();
    AmigoLCD::endCamera();
    if (screen)
        screen->forceDisplay(true);
    LOG_INFO("QR scanner stopped");
    disable();
}

int32_t QrScanner::runOnce()
{
    if (!running)
        return disable();
    if (millis() - startedMs > QR_SCAN_TIMEOUT_MS) {
        stop();
        return disable();
    }
    if (!AmigoCamera::capture()) {
        LOG_WARN("QR scanner: no frame from the camera");
        return 100;
    }
    AmigoLCD::showCamera(AmigoCamera::rgb565(), AmigoCamera::WIDTH, AmigoCamera::HEIGHT);

    int w, h;
    uint8_t *image = quirc_begin(decoder, &w, &h);
    memcpy(image, AmigoCamera::grey(), (size_t)w * h);
    quirc_end(decoder);

    for (int i = 0; i < quirc_count(decoder); i++) {
        static struct quirc_code code;
        static struct quirc_data data;
        quirc_extract(decoder, i, &code);
        if (quirc_decode(&code, &data) != QUIRC_SUCCESS)
            continue;
        LOG_INFO("QR scanner: read %d bytes: %.*s", data.payload_len, data.payload_len > 80 ? 80 : data.payload_len,
                 (const char *)data.payload);
        bool isChannel = parseChannelUrl((const char *)data.payload, data.payload_len);
        stop();
        if (isChannel)
            confirmScannedSet();
        else if (screen)
            screen->showSimpleBanner("Not a Meshtastic\nchannel QR code", 3000);
        return disable();
    }
    return 0;
}

#endif
