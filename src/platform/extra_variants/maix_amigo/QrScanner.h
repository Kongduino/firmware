#pragma once

#include "configuration.h"

#if defined(BOARD_SIPEED_MAIX_AMIGO) && defined(USE_AMIGO_CAMERA)

#include "concurrency/OSThread.h"

struct quirc;

/**
 * Scans a Meshtastic channel QR code with the Amigo's rear camera, showing
 * the camera's picture in place of the UI while it runs, then asks before
 * applying the channels it holds.
 */
class QrScanner : public concurrency::OSThread
{
  public:
    QrScanner();

    void start();
    void stop();
    bool isRunning() const { return running; }

  protected:
    int32_t runOnce() override;

  private:
    bool running = false;
    uint32_t startedMs = 0;
    struct quirc *decoder = nullptr;
};

extern QrScanner *qrScanner;

#endif
