#include <cstdio>
#include "fb-shim.h"
#include "connection.h"
#include "shim.h"
#include "qtfb-client/qtfb-client.h"

// Ehhh..
#include <linux/fb.h>
#undef _IOW
#undef _IOWR
#define _IOWR _IOW
#define _IOW(_, nr, __) (nr | 0x40484600)
#include "mxcfb.h"

#define BYTES_PER_PIXEL 2
#define FILE_FB "/dev/fb0"

#ifdef _32BITFIXEDINFO
struct _32_bit_fb_fix_screeninfo {
    uint8_t id[16];
    uint32_t smem_start;
    uint32_t smem_len;
    uint32_t fb_type;
    uint32_t type_aux;
    uint32_t visual;
    uint16_t xpanstep;
    uint16_t ypanstep;
    uint16_t ywrapstep;
    uint32_t line_length;
    uint32_t mmio_start;
    uint32_t mmio_len;
    uint32_t accel;
    uint16_t capabilities;
    uint16_t reserved[2];
};
#define remapped_fb_var_screeninfo _32_bit_fb_fix_screeninfo
#else
#define remapped_fb_var_screeninfo fb_fix_screeninfo
#endif

bool respectAppRefreshMode;
bool respectFullRefreshRequests;

int fbShimOpen(const char *file) {
    return strcmp(file, FILE_FB) == 0 ? shmFD : INTERNAL_SHIM_NOT_APPLICABLE; 
}

int fbShimClose(int fd) {
    return fd == shmFD ? 0 : INTERNAL_SHIM_NOT_APPLICABLE;
}

int translateWaveformMode(int waveformMode) {
    switch(waveformMode) {
        // GC16 refresh mode
        case 0x02:
            return REFRESH_MODE_CONTENT;
        // GL16 refresh mode
        case 0x03:
            return REFRESH_MODE_UI;
        // DU refresh mode
        case 0x01:
            return REFRESH_MODE_FAST;
        // A2 refresh mode
        case 0x04:
            return REFRESH_MODE_ANIMATE;
        // Fallback to UI mode for unsupported modes
        default:
            return REFRESH_MODE_UI;
    }
}

int fbShimIoctl(int fd, unsigned long request, char *ptr) {
    if (fd == shmFD) {
        if (request == MXCFB_SEND_UPDATE) {
            mxcfb_update_data *update = (mxcfb_update_data *) ptr;
            if(respectAppRefreshMode) {
                int thisRefreshMode = translateWaveformMode(update->waveform_mode);
                if(thisRefreshMode != clientConnection->getRefreshMode()) {
                    clientConnection->setRefreshMode(thisRefreshMode);
                }
            }

            clientConnection->sendPartialUpdate(
                update->update_region.left,
                update->update_region.top,
                update->update_region.width,
                update->update_region.height
            );

            if(update->update_mode == UPDATE_MODE_FULL && respectFullRefreshRequests) {
                clientConnection->requestFullRefresh();
            }

            return 0;
        } else if (request == MXCFB_SET_AUTO_UPDATE_MODE) {
            return 0;
        } else if (request == MXCFB_WAIT_FOR_UPDATE_COMPLETE) {
            // TODO ??
            return 0;
        }
        else if (request == FBIOGET_VSCREENINFO) {
            fb_var_screeninfo *screeninfo = (fb_var_screeninfo *)ptr;
            screeninfo->xres = clientConnection->width();
            screeninfo->yres = clientConnection->height();
            screeninfo->grayscale = 0;
            screeninfo->bits_per_pixel = 8 * BYTES_PER_PIXEL;
            screeninfo->xres_virtual = clientConnection->width();
            screeninfo->yres_virtual = clientConnection->height();

            // Kernel fb rotate semantics (0, 90cw=1, 180=2, 90ccw=3) vs the
            // packet's FBController::Rotation (Deg0=0, Deg90L=1, Deg90R=2,
            // Deg180=3): 1 and 2 swap. Measured on an rM2, folio landscape is
            // loader Deg90L (1) -> reported 3.
            if (shimRotation && getenv("QTFB_SHIM_REPORT_ROTATION") != NULL) {
                switch (shimRotation) {
                case 1: screeninfo->rotate = 3; break;  // Deg90L -> FB_ROTATE_LEFT
                case 2: screeninfo->rotate = 1; break;  // Deg90R -> FB_ROTATE_RIGHT
                case 3: screeninfo->rotate = 2; break;  // Deg180 -> FB_ROTATE_UP
                default: screeninfo->rotate = 0; break; // Deg0
                }
            }
            screeninfo->red.offset = 11;
            screeninfo->red.length = 5;
            screeninfo->green.offset = 5;
            screeninfo->green.length = 6;
            screeninfo->blue.offset = 0;
            screeninfo->blue.length = 5;
            return 0;
        }
        else if (request == FBIOPUT_VSCREENINFO) {
            return 0;
        } else if (request == FBIOGET_FSCREENINFO) {
            remapped_fb_var_screeninfo *screeninfo = (remapped_fb_var_screeninfo *)ptr;
            screeninfo->smem_len = clientConnection->shmSize;
            screeninfo->smem_start = (unsigned long) shmMemory;
            screeninfo->line_length = clientConnection->width() * BYTES_PER_PIXEL;
            constexpr char fb_id[] = "mxcfb";
            memcpy(screeninfo->id, fb_id, sizeof(fb_id));
            return 0;
        } else {
            CERR << "UNHANDLED IOCTL" << ' ' << request << std::endl;
            return 0;
        }
    }
    return INTERNAL_SHIM_NOT_APPLICABLE;
}
