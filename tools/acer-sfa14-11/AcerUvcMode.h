// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

// Private debug.acer_uvc commands for the 1bcf:28c4 MJPEG interface.
// Commands 0 (close), 1 (open VGA) and 2 (read latest) keep their original ABI.
typedef struct {
    unsigned command, frameIndex, width, height;
} AcerUvcMode;

static const AcerUvcMode acerUvcModes[] = {
    {1, 6, 640, 480},
    {3, 3, 1280, 720},
    {4, 1, 1920, 1080},
};

static inline const AcerUvcMode *acerUvcMode(unsigned command)
{
    for (unsigned i = 0; i < sizeof(acerUvcModes) / sizeof(acerUvcModes[0]); ++i)
        if (acerUvcModes[i].command == command) return &acerUvcModes[i];
    return 0;
}

static inline unsigned acerUvcCapacity(const AcerUvcMode *mode)
{
    return mode->width * mode->height * 2;
}
