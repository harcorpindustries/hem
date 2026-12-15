#include "app/ui_scale.h"

#include "app/theme.h"

#include <math.h>

#define PI 3.14159265358979323846

double hem_screen_ppi(const HemScreen *scr, int *source) {
    int src = HEM_SCALE_NO_SIZE;
    double ppi = 0.0;
    if (scr && scr->mm_w > 0 && scr->mm_h > 0 && scr->mode_w > 0 && scr->mode_h > 0) {
        const double k = scr->mode_in_points && scr->os_scale > 0.0f ? scr->os_scale : 1.0;
        const double pw = scr->mode_w * k, ph = scr->mode_h * k;
        const double dx = pw / (scr->mm_w / 25.4), dy = ph / (scr->mm_h / 25.4);
        /* square pixels: the two directions agree to 15 %, or the size is EDID junk (a size
         * in cm, an aspect ratio, a projector's nominal size) */
        if (dx >= HEM_UI_PPI_MIN && dx <= HEM_UI_PPI_MAX && fabs(dx - dy) <= 0.15 * dx) {
            ppi = 0.5 * (dx + dy);
            src = HEM_SCALE_PHYSICAL;
        } else {
            src = HEM_SCALE_IMPLAUSIBLE;
        }
    }
    if (source) {
        *source = src;
    }
    return ppi;
}

double hem_ui_cap_arcmin(double scale, double ppi) {
    if (ppi <= 0.0) {
        return 0.0;
    }
    const double mm = HEM_TYPE_BASE * scale * HEM_UI_CAP_PER_PX * 25.4 / ppi;
    return 2.0 * atan(0.5 * mm / HEM_UI_VIEW_MM) * 180.0 / PI * 60.0;
}

/* the scale at which the base text's capital height subtends `arcmin` on a `ppi` display */
static double scale_for_arcmin(double arcmin, double ppi) {
    const double mm = 2.0 * HEM_UI_VIEW_MM * tan(0.5 * arcmin / 60.0 * PI / 180.0);
    return mm * ppi / 25.4 / (HEM_TYPE_BASE * HEM_UI_CAP_PER_PX);
}

float hem_ui_scale_compute(const HemScreen *scr, int pct, int comfortable, HemScaleInfo *info) {
    const double os = scr && scr->os_scale > 0.0f ? scr->os_scale : 1.0;
    int source = HEM_SCALE_NO_SIZE;
    const double ppi = hem_screen_ppi(scr, &source);
    if (pct <= 0) {
        pct = 100;
    }
    /* 100 % is the system's own scale, as the platforms size their apps (the size of HEM
     * 1.8); "Comfortable for this screen" fine-tunes it toward the target angle first */
    double base = os;
    if (comfortable && ppi > 0.0) {
        const double f = scale_for_arcmin(HEM_UI_ARCMIN_TARGET, ppi) / os;
        base = os * (f < HEM_UI_AUTO_MIN ? HEM_UI_AUTO_MIN
                                         : (f > HEM_UI_AUTO_MAX ? HEM_UI_AUTO_MAX : f));
    }
    double s = base * pct / 100.0;
    /* the floors, where the monitor's density is known: a 24 px row never under the physical
     * size of 24 CSS reference pixels at the viewing distance (WCAG 2.2 2.5.8); and, in the
     * comfortable mode, the capital never under HEM_UI_ARCMIN_MIN */
    int floored = 0;
    if (ppi > 0.0) {
        const double text = comfortable ? scale_for_arcmin(HEM_UI_ARCMIN_MIN, ppi) : 0.0;
        const double ref_mm =
            HEM_UI_TARGET_CSS_PX * HEM_UI_VIEW_MM * tan(HEM_UI_REF_PX_DEG * PI / 180.0);
        const double target = ref_mm * ppi / 25.4 / HEM_UI_ROW;
        const double least = text > target ? text : target;
        if (s < least) {
            s = least;
            floored = 1;
        }
    }
    if (comfortable) {
        s = ceil(s * 16.0 - 1e-9) / 16.0; /* sixteenths, rounded up so the floors still hold */
    }
    /* the layout needs HEM_UI_LEAST_W x _H logical px: on a monitor too small for the size
     * asked (200 % on a 13 in laptop at 2x), the largest scale that leaves it that much */
    int capped = 0;
    if (scr && scr->work_w > 0 && scr->work_h > 0) {
        const double cw = scr->work_w / HEM_UI_LEAST_W, ch = scr->work_h / HEM_UI_LEAST_H;
        const double cap = floor((cw < ch ? cw : ch) * 16.0 + 1e-9) / 16.0;
        if (s > cap && cap >= 1.0) {
            s = cap;
            capped = 1;
        }
    }
    if (s < 0.5) {
        s = 0.5;
    } else if (s > 6.0) {
        s = 6.0;
    }
    if (info) {
        info->scale = (float)s;
        info->factor = (float)(s / os);
        info->ppi = (float)ppi;
        info->cap_arcmin = (float)hem_ui_cap_arcmin(s, ppi);
        info->source = source;
        info->floored = floored;
        info->capped = capped;
    }
    return (float)s;
}

int hem_layout_class(float w, int prev) {
    const float h = HEM_LAYOUT_HYSTERESIS;
    if (prev == HEM_LAYOUT_COMPACT && w < HEM_LAYOUT_COMPACT_BELOW + h) {
        return HEM_LAYOUT_COMPACT;
    }
    if (prev == HEM_LAYOUT_WIDE && w >= HEM_LAYOUT_WIDE_FROM - h) {
        return HEM_LAYOUT_WIDE;
    }
    if (prev == HEM_LAYOUT_REGULAR && w >= HEM_LAYOUT_COMPACT_BELOW - h &&
        w < HEM_LAYOUT_WIDE_FROM + h) {
        return HEM_LAYOUT_REGULAR;
    }
    if (w < HEM_LAYOUT_COMPACT_BELOW) {
        return HEM_LAYOUT_COMPACT;
    }
    return w >= HEM_LAYOUT_WIDE_FROM ? HEM_LAYOUT_WIDE : HEM_LAYOUT_REGULAR;
}
